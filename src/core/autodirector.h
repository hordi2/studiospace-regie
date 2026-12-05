#pragma once
#include <obs.h>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <atomic>
#include <memory>

class Studio;
class AudioMixer;
class QTimer;

// The automatic director: listens to the microphones and puts on air the shot
// of whoever speaks, a wide shot when several people talk or nobody does.
// Every rule can be changed; the director can take back control any time.
class AutoDirector : public QObject {
	Q_OBJECT
public:
	struct Rules {
		QHash<QString, QString> voiceShot; // microphone name → shot name
		QString wideShot;                  // shot for conversations and silences
		int minShotMs = 3000;   // never leave a shot before this
		int reactMs = 900;      // a voice must lead this long to get the shot
		int silenceMs = 6000;   // nobody speaks this long: wide shot
		int duoMs = 2500;       // two voices this long: wide shot
		float thresholdDb = -38.0f;
		bool smooth = true;     // transition (else a cut)
	};

	AutoDirector(Studio *studio, AudioMixer *mixer, QObject *parent = nullptr);
	~AutoDirector() override;

	bool enabled() const { return m_enabled; }
	void setEnabled(bool on);
	Rules &rules() { return m_rules; }
	void rulesChanged(); // after editing rules(): re-listen to the right mics

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void decided(const QString &why); // "Nadia parle → Nadia"
	void stateChanged();

private:
	struct Ear {
		obs_source_t *source = nullptr;
		std::atomic<float> peak{0.0f};
		qint64 loudSinceMs = -1;
		qint64 lastLoudMs = -1;
	};
	static void onAudio(void *param, obs_source_t *src, const struct audio_data *data, bool muted);
	void listen();
	void unlisten();
	void tick();
	int shotIndex(const QString &name) const;
	void take(int shot, const QString &why);

	Studio *m_studio;
	AudioMixer *m_mixer;
	Rules m_rules;
	bool m_enabled = false;
	QHash<QString, std::shared_ptr<Ear>> m_ears; // by microphone name
	QTimer *m_timer;
	QElapsedTimer m_clock;
	qint64 m_lastSwitchMs = -100000;
	qint64 m_duoSinceMs = -1;
	qint64 m_silenceSinceMs = 0;
};
