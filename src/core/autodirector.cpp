#include "autodirector.h"
#include "audiomixer.h"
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
		if (s.micIndex < 0 || !m_rules.voiceShot.contains(s.name))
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

void AutoDirector::take(int shot, const QString &why)
{
	if (shot < 0 || shot == m_studio->program())
		return;
	m_studio->setPreview(shot);
	if (m_rules.smooth)
		m_studio->autoTransition();
	else
		m_studio->cut();
	m_lastSwitchMs = m_clock.elapsed();
	emit decided(why);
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

	if (now - m_lastSwitchMs < m_rules.minShotMs)
		return;
	const int wide = shotIndex(m_rules.wideShot);
	if (m_duoSinceMs >= 0 && now - m_duoSinceMs >= m_rules.duoMs) {
		if (wide >= 0 && wide != m_studio->program())
			take(wide, T("Plusieurs voix → plan large"));
		return;
	}
	if (m_silenceSinceMs >= 0 && now - m_silenceSinceMs >= m_rules.silenceMs) {
		if (wide >= 0 && wide != m_studio->program())
			take(wide, T("Silence → plan large"));
		return;
	}
	if (talking == 1 && !leader.isEmpty()) {
		const Ear &e = *m_ears.value(leader);
		if (now - e.loudSinceMs >= m_rules.reactMs) {
			const QString shotName = m_rules.voiceShot.value(leader);
			const int shot = shotIndex(shotName);
			if (shot >= 0 && shot != m_studio->program())
				take(shot, QString(T("%1 parle → %2")).arg(leader, shotName));
		}
	}
}

bool AutoDirector::save(const QString &path) const
{
	QJsonObject voices;
	for (auto it = m_rules.voiceShot.begin(); it != m_rules.voiceShot.end(); ++it)
		voices[it.key()] = it.value();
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
					  {"transition", m_rules.smooth}})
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
	return true;
}
