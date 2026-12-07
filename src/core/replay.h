#pragma once
#include <QObject>
#include <QString>
#include <obs.h>

class Studio;
class Broadcaster;
class IsoRecorder;
class QTimer;

// Slow-motion replay on air, like a sports replay: the last seconds of a
// camera (its own file, being written) or of the programme go on air in slow
// motion with the transition, then the régie comes back to the shot on air.
// The replay is written in the programme log, so the editing studio puts it
// in the timeline too.
class Replay : public QObject {
	Q_OBJECT
public:
	Replay(Studio *studio, Broadcaster *broadcaster, IsoRecorder *iso, QObject *parent = nullptr);
	~Replay() override;

	int seconds() const { return m_seconds; }
	void setSeconds(int s);
	int speedPercent() const { return m_speed; }
	void setSpeedPercent(int p);
	// -1 = programme, 0.. = camera of the recording.
	int angle() const { return m_angle; }
	void setAngle(int a) { m_angle = a; }

	bool ready() const; // recording, so there is something to replay
	bool playing() const { return m_source != nullptr || m_waiting; }
	bool play(QString *error = nullptr);
	void stop(); // back to the shot on air

signals:
	void changed();

private:
	void release();
	void onSaved(int angle, const QString &path);
	bool m_waiting = false;
	qint64 m_pendingFrom = 0;
	int m_pendingAngle = -1;

	Studio *m_studio;
	Broadcaster *m_broadcaster;
	IsoRecorder *m_iso;
	int m_seconds = 8, m_speed = 50, m_angle = -1;
	obs_source_t *m_source = nullptr;
	QTimer *m_end = nullptr;
};
