#include "autodirector.h"
#include "audiomixer.h"
#include "ptz.h"
#include "studio.h"
#include "ui/i18n.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <cmath>

AutoDirector::AutoDirector(Studio *studio, AudioMixer *mixer, QObject *parent)
	: QObject(parent), m_studio(studio), m_mixer(mixer), m_timer(new QTimer(this))
{
	m_clock.start();
	m_timer->setInterval(100);
	connect(m_timer, &QTimer::timeout, this, &AutoDirector::tick);
	connect(mixer, &AudioMixer::changed, this, [this] {
		if (m_enabled)
			listen();
	});
}

AutoDirector::~AutoDirector() { unlisten(); }

void AutoDirector::onAudio(void *param, obs_source_t *, const struct audio_data *data, bool muted)
{
	auto *ear = static_cast<Ear *>(param);
	float peak = 0.0f;
	if (!muted)
		for (int ch = 0; ch < 2; ++ch) {
			const auto *s = reinterpret_cast<const float *>(data->data[ch]);
			if (!s)
				continue;
			for (uint32_t i = 0; i < data->frames; ++i)
				peak = std::max(peak, std::fabs(s[i]));
		}
	// Keep the loudest block until the director reads it.
	float old = ear->peak.load();
	while (peak > old && !ear->peak.compare_exchange_weak(old, peak)) {
	}
}

void AutoDirector::listen()
{
	unlisten();
	for (const AudioMixer::Strip &s : m_mixer->strips()) {
		if (!m_rules.voiceShot.contains(s.name))
			continue;
		auto ear = std::make_shared<Ear>();
		ear->source = s.source;
		obs_source_add_audio_capture_callback(s.source, &AutoDirector::onAudio, ear.get());
		m_ears.insert(s.name, ear);
	}
}

void AutoDirector::unlisten()
{
	for (const auto &ear : std::as_const(m_ears))
		obs_source_remove_audio_capture_callback(ear->source, &AutoDirector::onAudio, ear.get());
	m_ears.clear();
}

void AutoDirector::setEnabled(bool on)
{
	if (on == m_enabled)
		return;
	m_enabled = on;
	if (on) {
		listen();
		m_silenceSinceMs = m_clock.elapsed();
		m_duoSinceMs = -1;
		m_onAirVoice.clear();
		m_voiceSinceMs = m_cutawayUntilMs = m_pendingUntilMs = -1;
		m_camAt.clear();
		m_timer->start();
		emit decided(T("À l'écoute des micros…"));
	} else {
		m_timer->stop();
		unlisten();
		emit decided(T("Arrêté : vous réalisez à la main."));
	}
	emit stateChanged();
}

void AutoDirector::rulesChanged()
{
	if (m_enabled)
		listen();
	emit stateChanged();
}

int AutoDirector::shotIndex(const QString &name) const
{
	const auto &shots = m_studio->shots();
	for (int i = 0; i < shots.size(); ++i)
		if (shots[i].name == name)
			return i;
	return -1;
}

void AutoDirector::goOnAir(int shot, const QString &why)
{
	if (shot < 0 || shot >= m_studio->shots().size())
		return;
	if (shot != m_studio->program()) {
		if (m_studio->preview() != shot)
			m_studio->setPreview(shot);
		if (m_rules.smooth)
			m_studio->autoTransition();
		else
			m_studio->cut();
	}
	m_lastSwitchMs = m_clock.elapsed();
	emit decided(why);
}

void AutoDirector::take(int shot, const QString &why, const QString &voice)
{
	if (shot < 0)
		return;
	const qint64 now = m_clock.elapsed();
	obs_source_t *cam = m_studio->shots()[shot].input;
	const int preset = voice.isEmpty() ? -1 : m_rules.voicePreset.value(voice, -1);
	m_onAirVoice = voice;
	m_voiceSinceMs = voice.isEmpty() ? -1 : now;
	if (preset < 0 || !cam || !Ptz::controllable(cam)) {
		if (shot != m_studio->program())
			goOnAir(shot, why);
		return;
	}
	const bool visible = m_studio->onProgram(cam);
	if (visible && shot == m_studio->program() && m_camAt.value(cam, -2) == preset)
		return; // already framed on this person
	if (!m_ptz)
		m_ptz = new Ptz(this);
	// The camera turns off air: when it is the one on air, the wide shot
	// covers the move; then it goes on air once framed.
	const int wide = shotIndex(m_rules.wideShot);
	const bool covered = visible && wide >= 0 && wide != shot && !m_studio->shotShows(wide, cam);
	if (covered) {
		goOnAir(wide, QString(T("%1 parle → plan large, la caméra tourne")).arg(voice));
	} else if (!visible && m_studio->preview() != shot) {
		m_studio->setPreview(shot); // its own shot position first, then the voice's
	}
	m_ptz->setCamera(cam);
	m_ptz->preset(preset, false);
	m_camAt[cam] = preset;
	if (visible && !covered) {
		// No other shot to hide the move: the camera follows on air.
		if (shot != m_studio->program())
			goOnAir(shot, why);
		m_lastSwitchMs = now;
		emit decided(QString(T("%1 parle → la caméra suit (position %2)")).arg(voice).arg(preset + 1));
		return;
	}
	m_pendingUntilMs = now + m_rules.moveMs;
	QTimer::singleShot(m_rules.moveMs, this, [this, shot, why, preset] {
		m_pendingUntilMs = -1;
		if (!m_enabled)
			return;
		goOnAir(shot, QString(T("%1 · position %2")).arg(why).arg(preset + 1));
		m_voiceSinceMs = m_clock.elapsed();
	});
}

void AutoDirector::tick()
{
	const qint64 now = m_clock.elapsed();
	const float threshold = std::pow(10.0f, m_rules.thresholdDb / 20.0f);
	QString leader;
	float leaderPeak = 0.0f;
	int talking = 0;
	for (auto it = m_ears.begin(); it != m_ears.end(); ++it) {
		Ear &e = *it.value();
		const float peak = e.peak.exchange(0.0f);
		if (peak >= threshold) {
			if (e.loudSinceMs < 0)
				e.loudSinceMs = now;
			e.lastLoudMs = now;
		} else if (e.lastLoudMs >= 0 && now - e.lastLoudMs > 400) {
			e.loudSinceMs = -1; // short breaths between words do not count as silence
		}
		if (e.loudSinceMs >= 0) {
			++talking;
			if (peak > leaderPeak) {
				leaderPeak = peak;
				leader = it.key();
			}
		}
	}
	if (talking == 0) {
		if (m_silenceSinceMs < 0)
			m_silenceSinceMs = now;
	} else {
		m_silenceSinceMs = -1;
	}
	m_duoSinceMs = talking >= 2 ? (m_duoSinceMs < 0 ? now : m_duoSinceMs) : -1;

	if (m_pendingUntilMs >= 0)
		return; // a camera is turning: the shot goes on air when it is framed
	if (now - m_lastSwitchMs < m_rules.minShotMs)
		return;
	const int wide = shotIndex(m_rules.wideShot);
	const int program = m_studio->program();
	// The priority voice (pastor, host) is taken even when others talk too.
	if (!m_rules.priorityVoice.isEmpty() && m_ears.contains(m_rules.priorityVoice)) {
		const Ear &p = *m_ears.value(m_rules.priorityVoice);
		if (p.loudSinceMs >= 0 && now - p.loudSinceMs >= m_rules.reactMs && talking >= 2) {
			leader = m_rules.priorityVoice;
			talking = 1;
			m_duoSinceMs = -1;
		}
	}
	if (m_duoSinceMs >= 0 && now - m_duoSinceMs >= m_rules.duoMs) {
		if (wide >= 0 && wide != program) {
			take(wide, T("Plusieurs voix → plan large"));
		}
		return;
	}
	if (m_silenceSinceMs >= 0 && now - m_silenceSinceMs >= m_rules.silenceMs) {
		if (wide >= 0 && wide != program)
			take(wide, T("Silence → plan large"));
		return;
	}
	if (talking == 1 && !leader.isEmpty()) {
		const Ear &e = *m_ears.value(leader);
		const QString shotName = m_rules.voiceShot.value(leader);
		const int shot = shotIndex(shotName);
		if (shot < 0)
			return;
		const bool hisShotOnAir = shot == program && m_onAirVoice == leader;
		if (hisShotOnAir) {
			// Long monologue: a short cutaway, then back to the speaker.
			if (m_rules.cutawayMs > 0 && wide >= 0 && wide != shot && m_voiceSinceMs >= 0 &&
			    now - m_voiceSinceMs >= m_rules.cutawayMs) {
				take(wide, QString(T("Plan de coupe pendant que %1 parle")).arg(leader));
				m_cutawayUntilMs = now + m_rules.cutawayLenMs;
			}
			return;
		}
		if (m_cutawayUntilMs >= 0 && now < m_cutawayUntilMs)
			return;
		m_cutawayUntilMs = -1;
		if (now - e.loudSinceMs >= m_rules.reactMs)
			take(shot, QString(T("%1 parle → %2")).arg(leader, shotName), leader);
	}
}

void AutoDirector::applyPace(Rules &r, const QString &pace)
{
	if (pace == "calme") {
		r.minShotMs = 5000;
		r.reactMs = 1500;
		r.silenceMs = 9000;
		r.duoMs = 4000;
	} else if (pace == "vif") {
		r.minShotMs = 1800;
		r.reactMs = 500;
		r.silenceMs = 4000;
		r.duoMs = 1800;
	} else {
		r.minShotMs = 3000;
		r.reactMs = 900;
		r.silenceMs = 6000;
		r.duoMs = 2500;
	}
}

QString AutoDirector::paceOf(const Rules &r)
{
	for (const char *p : {"calme", "normal", "vif"}) {
		Rules x = r;
		applyPace(x, p);
		if (x.minShotMs == r.minShotMs && x.reactMs == r.reactMs && x.silenceMs == r.silenceMs && x.duoMs == r.duoMs)
			return p;
	}
	return {};
}

int AutoDirector::autoPair()
{
	int n = 0;
	const auto &shots = m_studio->shots();
	for (const AudioMixer::Strip &s : m_mixer->strips()) {
		if (m_rules.voiceShot.contains(s.name))
			continue;
		QString found;
		for (const Shot &sh : shots)
			if (sh.input == s.source || sh.name.compare(s.name, Qt::CaseInsensitive) == 0) {
				found = sh.name;
				break;
			}
		if (found.isEmpty() && s.name.size() >= 3)
			for (const Shot &sh : shots)
				if (sh.name.contains(s.name, Qt::CaseInsensitive) || s.name.contains(sh.name, Qt::CaseInsensitive)) {
					found = sh.name;
					break;
				}
		if (!found.isEmpty() && found != m_rules.wideShot) {
			m_rules.voiceShot.insert(s.name, found);
			++n;
		}
	}
	if (m_rules.wideShot.isEmpty())
		for (const Shot &sh : shots)
			if (sh.name.contains(T("large"), Qt::CaseInsensitive) || sh.name.contains("wide", Qt::CaseInsensitive)) {
				m_rules.wideShot = sh.name;
				break;
			}
	rulesChanged();
	return n;
}

bool AutoDirector::save(const QString &path) const
{
	QJsonObject voices, presets;
	for (auto it = m_rules.voiceShot.begin(); it != m_rules.voiceShot.end(); ++it)
		voices[it.key()] = it.value();
	for (auto it = m_rules.voicePreset.begin(); it != m_rules.voicePreset.end(); ++it)
		presets[it.key()] = it.value();
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(QJsonObject{{"version", 1},
					  {"actif", m_enabled},
					  {"voix", voices},
					  {"plan_large", m_rules.wideShot},
					  {"plan_minimum_ms", m_rules.minShotMs},
					  {"reaction_ms", m_rules.reactMs},
					  {"silence_ms", m_rules.silenceMs},
					  {"duo_ms", m_rules.duoMs},
					  {"seuil_db", m_rules.thresholdDb},
					  {"transition", m_rules.smooth},
					  {"positions", presets},
					  {"mouvement_ms", m_rules.moveMs},
					  {"voix_prioritaire", m_rules.priorityVoice},
					  {"plan_de_coupe_ms", m_rules.cutawayMs}})
			.toJson());
	return true;
}

bool AutoDirector::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
	m_rules.voiceShot.clear();
	const QJsonObject voices = o["voix"].toObject();
	for (auto it = voices.begin(); it != voices.end(); ++it)
		m_rules.voiceShot.insert(it.key(), it.value().toString());
	m_rules.wideShot = o["plan_large"].toString();
	m_rules.minShotMs = o["plan_minimum_ms"].toInt(3000);
	m_rules.reactMs = o["reaction_ms"].toInt(900);
	m_rules.silenceMs = o["silence_ms"].toInt(6000);
	m_rules.duoMs = o["duo_ms"].toInt(2500);
	m_rules.thresholdDb = float(o["seuil_db"].toDouble(-38.0));
	m_rules.smooth = o["transition"].toBool(true);
	m_rules.voicePreset.clear();
	const QJsonObject presets = o["positions"].toObject();
	for (auto it = presets.begin(); it != presets.end(); ++it)
		m_rules.voicePreset.insert(it.key(), it.value().toInt());
	m_rules.moveMs = o["mouvement_ms"].toInt(1500);
	m_rules.priorityVoice = o["voix_prioritaire"].toString();
	m_rules.cutawayMs = o["plan_de_coupe_ms"].toInt(0);
	return true;
}
