#pragma once
#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QVector>
#include <obs.h>

class Studio;
class Broadcaster;

// Records each camera in its own file while the programme is recorded
// ("ISO" recording, like an ATEM ISO): "<recording> ISO 1 Caméra.mkv"…
// Next to them, "<recording>.iso.json" says which file is which angle and
// keeps the log of the programme (which shot went on air, when, with which
// transition), so the editing studio rebuilds the live as a multicam
// project that can be re-cut afterwards.
class IsoRecorder : public QObject {
	Q_OBJECT
public:
	static constexpr int kMaxAngles = 8;

	IsoRecorder(Studio *studio, Broadcaster *broadcaster, QObject *parent = nullptr);
	~IsoRecorder() override;

	bool enabled() const { return m_enabled; }
	void setEnabled(bool on);
	bool active() const { return !m_angles.isEmpty(); }
	int angleCount() const { return int(m_angles.size()); }
	// "<recording>.iso.json" of the current or last recording.
	QString logFile() const { return m_logFile; }

	static QString logFileFor(const QString &recording);

signals:
	void changed();

private:
	struct Angle {
		QString name;
		QString file;
		obs_source_t *input = nullptr; // not owned
		obs_scene_t *scene = nullptr;
		obs_view_t *view = nullptr;
		video_t *video = nullptr;
		obs_encoder_t *venc = nullptr;
		obs_output_t *output = nullptr;
		qint64 offsetMs = 0; // started this long after the programme file
	};
	void onRecordingState();
	void start(const QString &recording);
	void stop();
	void release(Angle &a);
	void logProgram(int shot, const QString &transition, int durationMs);
	void writeLog();
	int angleOf(obs_source_t *input) const;

	Studio *m_studio;
	Broadcaster *m_broadcaster;
	bool m_enabled = true;
	QString m_recording, m_logFile;
	QVector<Angle> m_angles;
	QJsonArray m_programme;
	qint64 m_endMs = 0;
};
