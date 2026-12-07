#include "replay.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "isorecorder.h"
#include "studio.h"
#include "ui/i18n.h"
#include <QTimer>
#include <algorithm>

Replay::Replay(Studio *studio, Broadcaster *broadcaster, IsoRecorder *iso, QObject *parent)
	: QObject(parent), m_studio(studio), m_broadcaster(broadcaster), m_iso(iso)
{
	m_seconds = std::clamp(appsettings::get("ralenti/secondes", 8).toInt(), 3, 20);
	m_speed = std::clamp(appsettings::get("ralenti/vitesse", 50).toInt(), 20, 100);
	m_end = new QTimer(this);
	m_end->setSingleShot(true);
	connect(m_end, &QTimer::timeout, this, &Replay::stop);
	// A cut or a transition in the régie ends the replay.
	if (m_iso)
		connect(m_iso, &IsoRecorder::replaySaved, this, &Replay::onSaved);
	connect(m_studio, &Studio::insertChanged, this, [this](bool on) {
		if (!on && m_source) {
			m_end->stop();
			release();
		}
	});
}

Replay::~Replay()
{
	release();
}

void Replay::setSeconds(int s)
{
	m_seconds = std::clamp(s, 3, 20);
	appsettings::set("ralenti/secondes", m_seconds);
	emit changed();
}

void Replay::setSpeedPercent(int p)
{
	m_speed = std::clamp(p, 20, 100);
	appsettings::set("ralenti/vitesse", m_speed);
	emit changed();
}

bool Replay::ready() const
{
	return m_broadcaster->recording() && m_broadcaster->recordMs() > 3000;
}

bool Replay::play(QString *error)
{
	if (m_source || m_waiting) {
		m_waiting = false;
		stop();
		return true;
	}
	if (!ready()) {
		if (error)
			*error = T("Le ralenti reprend l'enregistrement : lancez l'enregistrement d'abord.");
		return false;
	}
	// The last seconds kept in memory are written to a file, then played.
	const qint64 from = std::max<qint64>(0, m_broadcaster->recordMs() - m_seconds * 1000);
	const int angle = m_iso && !m_iso->angleFile(m_angle).isEmpty() ? m_angle : -1;
	if (!m_iso || !m_iso->saveReplay(angle)) {
		if (error)
			*error = T("La mémoire du ralenti n'est pas prête.");
		return false;
	}
	m_waiting = true;
	m_pendingFrom = from;
	m_pendingAngle = angle;
	emit changed();
	return true;
}

void Replay::onSaved(int angle, const QString &path)
{
	if (!m_waiting || angle != m_pendingAngle || path.isEmpty())
		return;
	m_waiting = false;
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "local_file", path.toUtf8().constData());
	obs_data_set_bool(d, "is_local_file", true);
	obs_data_set_bool(d, "looping", false);
	obs_data_set_bool(d, "restart_on_activate", false);
	obs_data_set_bool(d, "close_when_inactive", false);
	obs_data_set_bool(d, "hw_decode", true);
	obs_data_set_int(d, "speed_percent", m_speed);
	m_source = obs_source_create_private("ffmpeg_source", "StudioSpace ralenti", d);
	obs_data_release(d);
	if (!m_source) {
		emit changed();
		return;
	}
	obs_source_set_muted(m_source, true); // the sound of the live goes on
	obs_source_inc_showing(m_source);
	// The file holds the last ~25 s: start `seconds` before its end.
	obs_source_t *src = m_source;
	QTimer::singleShot(150, this, [this, src] {
		if (m_source != src)
			return;
		const int64_t dur = obs_source_media_get_duration(src);
		if (dur > m_seconds * 1000)
			obs_source_media_set_time(src, dur - m_seconds * 1000);
		if (qEnvironmentVariableIsSet("STUDIOSPACE_SYNC_DEBUG"))
			fprintf(stderr, "ralenti: durée %lld, départ %lld\n", (long long)dur, (long long)obs_source_media_get_time(src));
		QTimer::singleShot(80, this, [this, src] {
			if (m_source != src)
				return;
			m_studio->showInsert(src);
			if (m_iso)
				m_iso->logReplay(m_pendingAngle, m_pendingFrom, m_speed, m_studio->durationMs());
			// Shown for the replayed seconds at the slow speed, then back.
			m_end->start(m_seconds * 1000 * 100 / m_speed);
		});
	});
	emit changed();
}

void Replay::stop()
{
	m_end->stop();
	if (m_studio->insertOnAir())
		m_studio->endInsert(); // releases through insertChanged
	else
		release();
}

void Replay::release()
{
	if (!m_source)
		return;
	obs_source_t *src = m_source;
	m_source = nullptr;
	// Kept until the transition back is over.
	QTimer::singleShot(m_studio->durationMs() + 500, [src] {
		obs_source_dec_showing(src);
		obs_source_release(src);
	});
	emit changed();
}
