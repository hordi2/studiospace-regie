#pragma once
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QVector>

class Engine;
class QTimer;
struct obs_source;
struct audio_data;

// "Synchro au clap": one clap in front of a camera sets every microphone's
// delay so sound and picture match, without counting milliseconds by hand.
//
// The reference is the camera's own sound when it carries one (HDMI / SDI
// cameras do, and it is in step with their picture); the time of the loudest
// peak there is compared with the peak on each microphone. A camera without
// sound falls back on its picture: the clap is the frame where the hands stop
// moving all at once (precise to about one frame).
//
// While it listens, the delays of the camera and the microphones are set to
// 0, so the measure does not depend on how libobs stamps delayed audio. The
// camera's own delay is put back at the end; the microphones get the result
// (or their old value back when nothing was heard).
class ClapSync : public QObject {
	Q_OBJECT
public:
	struct Result {
		obs_source *mic = nullptr;
		bool heard = false;
		int offsetMs = 0;   // the delay to give the microphone
		int oldMs = 0;      // its delay before the measure
	};
	ClapSync(Engine *engine, QObject *parent = nullptr);
	~ClapSync() override;

	// Listens for `ms` milliseconds (the person claps once during it).
	void start(obs_source *camera, const QVector<obs_source *> &mics, int ms = 5000);
	bool running() const { return m_running; }
	void cancel();
	// True when the reference was the camera's picture (no sound on it).
	bool usedPicture() const { return m_usedPicture; }
	QVector<Result> results() const { return m_results; }
	// Gives each heard microphone its new delay.
	void apply();

signals:
	void finished(bool ok);
	void progress(int msLeft);

private:
	struct Peak {
		float level = 0;
		qint64 atNs = 0;
	};
	static void onAudio(void *param, obs_source *src, const audio_data *data, bool muted);
	void finish();
	void stopListening();
	Engine *m_engine;
	QTimer *m_tick = nullptr, *m_frames = nullptr;
	obs_source *m_camera = nullptr;
	QVector<obs_source *> m_mics;
	QHash<obs_source *, qint64> m_oldOffset;
	mutable QMutex m_lock;
	QHash<obs_source *, Peak> m_peaks;
	// Picture fallback: motion of each frame and its time.
	QVector<double> m_motion;
	QVector<qint64> m_motionNs;
	QVector<uchar> m_prev;
	qint64 m_endNs = 0;
	bool m_running = false, m_usedPicture = false, m_cameraAudio = false;
	QVector<Result> m_results;
};
