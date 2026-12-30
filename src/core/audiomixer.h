#pragma once
#include <obs.h>
#include <QObject>
#include <QString>
#include <QVector>
#include <atomic>

class Studio;

// The sound side of the régie.
//
// Microphones are "live" inputs: each one sits on its own libobs output
// channel (1, 2, 3…) so it is always in the mix, whatever shot is on air.
// The sound of a shot (camera, phone, media) follows the picture: it is heard
// only while that shot is on air, through the program transition.
class AudioMixer : public QObject {
	Q_OBJECT
public:
	enum Effect { Denoise, Compressor, Gate, EffectCount };

	explicit AudioMixer(Studio *studio, QObject *parent = nullptr);
	~AudioMixer() override;

	// Microphones ---------------------------------------------------------
	bool addMic(const QString &name, const QString &deviceId);
	// Inputs of a digital desk on one USB cable, each on its own strip
	// (channels counted from 0; stereo = pairs 1-2, 3-4…).
	int addDeskInputs(const QString &device, const QVector<int> &channels, bool stereo);
	// Everything the computer plays (videos, music, a call), on its own strip.
	bool addComputerSound();
	// The sound of one application only (value from catalog::appSoundCategory()).
	bool addAppSound(const QString &name, const QString &value);
	void removeMic(int i);
	// Voice of a remote guest (its own strip, always in the mix).
	bool addGuestAudio(const QString &name, const QString &room);
	static bool isGuest(obs_source_t *s);
	const QVector<obs_source_t *> &mics() const { return m_mics; }

	// Sound of a camera, on or off at will. It is the camera's own sound (HDMI,
	// capture card, NDI, IP camera) and, for a camera that has its microphone
	// apart (USB webcam, iPhone by cable), that microphone on a strip named
	// after the camera. Off = muted: nothing of it goes on air.
	static AudioMixer *instance() { return s_instance; }
	obs_source_t *cameraMic(obs_source_t *camera) const; // the camera's microphone strip, or nullptr
	bool cameraSoundOn(obs_source_t *camera) const;
	// Turning on with no microphone known looks for the one of the same
	// device (same name); micDevice forces one. Returns false when the camera
	// has no sound of its own and no microphone was found.
	bool setCameraSound(obs_source_t *camera, bool on, const QString &micDevice = QString(),
			    const QString &micName = QString());
	// Device id of the microphone that looks like the camera's (same name), or "".
	static QString matchingMic(obs_source_t *camera, QString *name = nullptr);

	// Every strip of the console: microphones first, then shots with sound.
	struct Strip {
		obs_source_t *source;
		QString name;
		QString kind; // "Micro", "Suit l'image"
		int micIndex; // -1 for a shot
	};
	QVector<Strip> strips() const;

	// Per-strip controls (they act on the libobs source, so they are saved with it).
	static float volumeDb(obs_source_t *s);
	static void setVolumeDb(obs_source_t *s, float db);
	static bool listening(obs_source_t *s);
	static void setListening(obs_source_t *s, bool on);
	static bool hasEffect(obs_source_t *s, Effect e);
	static void setEffect(obs_source_t *s, Effect e, bool on);
	static QString effectLabel(Effect e);
	// Like OBS « Propriétés audio avancées »: both channels mixed into one
	// (a mic plugged in on one side only), left / right balance (0..1, 0.5 = middle).
	static bool mono(obs_source_t *s);
	static void setMono(obs_source_t *s, bool on);
	static float balance(obs_source_t *s);
	static void setBalance(obs_source_t *s, float v);
	// Priority voice: while it speaks, every other sound goes down (ducking,
	// a compressor keyed by this voice on each other strip).
	static bool priority(obs_source_t *s);
	void setPriority(obs_source_t *s, bool on);
	void applyPriorities();
	// More effects, in the strip's « Plus » menu.
	struct ExtraEffect {
		const char *id, *name;
		QString label;
	};
	static QVector<ExtraEffect> extraEffects();
	static bool hasExtra(obs_source_t *s, const ExtraEffect &e);
	static void setExtra(obs_source_t *s, const ExtraEffect &e, bool on);
	// VST 2 plugins installed on this computer (name, path), and the ones on a source.
	static QVector<QPair<QString, QString>> vstPlugins();
	static QVector<obs_source_t *> vstFilters(obs_source_t *s); // not referenced
	static bool addVst(obs_source_t *s, const QString &name, const QString &path);
	static void openVst(obs_source_t *filter); // the plugin's own window

	// Separate tracks in the recording: track 1 is always the full mix;
	// a strip can also go alone on track 2 to 5, for editing. Track 6 is the
	// "retour" the remote guests hear: every strip except the guests.
	static constexpr int kMaxTrack = 5;
	static int track(obs_source_t *s); // 0 = only in the mix
	void setTrack(obs_source_t *s, int track);
	uint32_t usedTracks() const; // bit k = track k+1 used
	void applyTracks();

	// Level of the final mix, in dBFS (updated from the audio thread).
	float masterPeakDb() const { return m_masterDb.load(); }

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void changed();

private:
	void attachMic(obs_source_t *src);
	void reassignChannels();
	static void onMix(void *param, size_t mixIdx, struct audio_data *data);

	static inline AudioMixer *s_instance = nullptr;
	Studio *m_studio;
	QVector<obs_source_t *> m_mics; // owned references
	std::atomic<float> m_masterDb{-100.0f};
};
