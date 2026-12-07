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
	// Camera files being written (for the replay on air).
	QString angleName(int i) const { return i >= 0 && i < m_angles.size() ? m_angles[i].name : QString(); }
	QString angleFile(int i) const { return i >= 0 && i < m_angles.size() ? m_angles[i].file : QString(); }
	qint64 angleOffset(int i) const { return i >= 0 && i < m_angles.size() ? m_angles[i].offsetMs : 0; }
	// A replay went on air: `fromMs` of the programme recording, shown
	// `speed` % slow, from the camera `angle` (-1 = programme).
	void logReplay(int angle, qint64 fromMs, int speedPercent, int durationMs);
	// The last seconds of a camera (-1 = programme) kept in memory are
	// written to a file; replaySaved() gives it.
	bool saveReplay(int angle);
	static constexpr int kReplaySeconds = 25;

signals:
	void changed();
	void replaySaved(int angle, const QString &path);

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
		obs_output_t *replay = nullptr; // last seconds in memory (replay on air)
		qint64 offsetMs = 0; // started this long after the programme file
	};
	struct ReplayCtx {
		IsoRecorder *self;
		int angle;
		obs_output_t *out;
	};
	static void onReplaySaved(void *data, calldata_t *cd);
	obs_output_t *makeReplay(obs_encoder_t *venc, obs_encoder_t *aenc, int angle);
	void dropReplay(obs_output_t *&o);
	obs_output_t *m_progReplay = nullptr;
	QVector<ReplayCtx *> m_ctx;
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
