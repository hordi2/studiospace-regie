#pragma once
#include <algorithm>
#include <obs.h>
#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

// A place the live goes to: YouTube, Facebook, Instagram, TikTok or any RTMP
// server. Platforms can be added freely; each one is a separate libobs output
// fed by the same encoders, so adding one costs network, not computer power.
struct Destination {
	QString platform; // "youtube", "facebook", "instagram", "tiktok", "custom"
	QString name;     // shown in the list
	QString server;   // rtmp(s)://…, srt://…, rist://… or https://… (WebRTC WHIP)
	QString key;      // stream key, SRT stream id or WHIP token (kept on this computer only)
	bool enabled = true;
	// Picture shape sent: "16:9" (the programme), "9:16" (TikTok, Reels,
	// Shorts), "1:1" or "4:5" (Instagram and Facebook feed, LinkedIn).
	QString format = "16:9";
	bool reframed() const { return format != "16:9"; }
	// Highest picture this platform takes: 0 = the programme as it is (4K goes
	// out in 4K), 1080 or 720 = scaled down. Facebook, Instagram and TikTok stop
	// at 1080p, so a 4K live sends 4K to YouTube and 1080p to them at once.
	int maxHeight = 0;

	// "rtmp", "srt", "rist" or "whip", read from the server address.
	QString protocol() const;
	// Enabled and complete: RTMP needs a key, SRT, RIST and WHIP may not.
	bool ready() const;

	// Live state (not saved).
	obs_output_t *output = nullptr;
	obs_service_t *service = nullptr;
	QString status; // "Prêt", "Connexion…", "En direct", "Reconnexion…", "Erreur : …"
	double kbps = 0;
	int dropped = 0;
	uint64_t lastBytes = 0;
};

class Vertical;

// What the network test recommends: the live quality and, for each
// destination, the highest picture it gets (same order as destinations()).
struct LivePlan {
	double upKbps = 0;        // sending speed measured
	int kbps = 0;             // live quality to choose (Diffusion › Qualité)
	QVector<int> maxHeight;   // per destination; -1 = not sent (switched off)
	QVector<int> destKbps;    // per destination, sound included
	int totalKbps = 0;
	bool fits = true;         // false: even the lowest quality is too much, use fewer platforms
};

struct PlatformPreset {
	QString id, label, server, help;
};

// Streaming to every enabled destination at once, and recording to disk.
// Lives have no time limit; the bitrate adapts when the network struggles.
class Broadcaster : public QObject {
	Q_OBJECT
public:
	explicit Broadcaster(QObject *parent = nullptr);
	~Broadcaster() override;

	static QVector<PlatformPreset> presets();
	static QStringList formats() { return {"16:9", "9:16", "1:1", "4:5"}; }
	void setVertical(Vertical *v);

	QVector<Destination> &destinations() { return m_dest; }
	void addDestination(const QString &platform);
	void removeDestination(int i);
	// Network test → quality per platform that the connection can carry.
	LivePlan recommend(double upKbps) const;
	void applyPlan(const LivePlan &plan);
	// During the live: one platform joins or leaves, the others go on.
	bool setDestinationLive(int i, bool on, QString *error = nullptr);

	// Streaming -----------------------------------------------------------
	bool startStreaming(QString *error = nullptr);
	void stopStreaming();
	bool streaming() const { return m_streaming; }
	// Subtitles inside the live picture (CEA-608 captions): viewers turn them
	// on with the CC button on YouTube, Facebook, Twitch… Returns how many
	// platforms got the line.
	int sendCaption(const QString &text, double seconds = 4.0);
	qint64 streamMs() const { return m_streaming ? m_streamClock.elapsed() : 0; }
	int videoKbps() const { return m_videoKbps; }
	void setVideoKbps(int kbps);
	// Shortest delay to the viewers (on by default): key image every second,
	// no B-frames, small send buffer, short sound buffer (next launch).
	static bool fastLive();
	void setFastLive(bool on);
	QString encoderLabel() const; // "Apple VideoToolbox (matériel)"…

	// Recording -------------------------------------------------------------
	bool startRecording(QString *error = nullptr);
	void stopRecording();
	bool recording() const { return m_recording; }
	qint64 recordMs() const { return m_recording ? m_recordClock.elapsed() : 0; }
	QString recordFolder() const { return m_recordFolder; }
	void setRecordFolder(const QString &f) { m_recordFolder = f; }
	QString lastRecording() const { return m_lastRecording; }
	// Also record the vertical 9:16 picture, in a second file.
	bool recordVertical() const { return m_recordVertical; }
	// Separate sound tracks in the recording (bit k = track k+1; track 1, the
	// full mix, is always there).
	void setRecordTracks(uint32_t mask) { m_recordTracks = mask | 1u; }
	uint32_t recordTracks() const { return m_recordTracks; }
	void setRecordVertical(bool on) { m_recordVertical = on; }
	// For the per-camera files (IsoRecorder): the recording's sound encoder,
	// and an H.264 encoder at recording quality on any picture.
	obs_encoder_t *recordAudioEncoder() const { return m_recAenc; }
	obs_encoder_t *recordVideoEncoder() const { return m_recVenc; }
	obs_encoder_t *createRecordVideoEncoder(const QString &name, video_t *video, int kbps) const;

	// Moments forts ----------------------------------------------------------
	// While live or recording, the last seconds are kept in memory; saveMoment()
	// writes them as MP4 clips ready to post (16:9, and 9:16 when the vertical
	// picture is on).
	bool momentsReady() const { return m_replay && obs_output_active(m_replay); }
	bool saveMoment();
	int momentSeconds() const { return m_momentSec; }
	void setMomentSeconds(int s) { m_momentSec = s; }
	// Seconds kept after the ★ too (the clip is written that much later).
	int momentAfter() const { return m_momentAfter; }
	void setMomentAfter(int s) { m_momentAfter = std::clamp(s, 0, 30); }
	QString momentsFolder() const;

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void stateChanged();       // started / stopped streaming or recording
	void statsChanged();       // once per second while live
	void momentFileSaved(const QString &path, bool vertical);

private:
	void ensureStreamEncoders();
	bool ensureWhipEncoders();
	bool startOne(Destination &d);
	bool hdr() const { return m_hdr; }
	obs_encoder_t *encoderFor(const Destination &d);
	static int defaultMaxHeight(const QString &platform);
	bool ensureVertical(QString *error);
	// Encoder of a reframed picture (9:16, 1:1, 4:5), made on first use.
	obs_encoder_t *formatEncoder(const QString &format, QString *error = nullptr);
	Vertical *formatPicture(const QString &format);
	void releaseFormats();
	void releaseVerticalEncoders();
	void releaseOutput(Destination &d);
	void pollStats();
	void startMoments();
	void stopMoments();
	static void onReplaySaved(void *data, calldata_t *cd);
	static void onReplaySavedV(void *data, calldata_t *cd);
	void emitMomentFile(obs_output_t *out, bool vertical);
	static void onOutputSignal(void *data, calldata_t *cd);

	QVector<Destination> m_dest;
	obs_encoder_t *m_venc = nullptr, *m_aenc = nullptr;
	// WebRTC (WHIP): H.264 without B-frames and Opus sound.
	obs_encoder_t *m_whipVenc = nullptr, *m_opus = nullptr;
	QMap<int, obs_encoder_t *> m_scaled; // programme scaled to 1080p / 720p, by height
	obs_encoder_t *m_recVenc = nullptr, *m_recAenc = nullptr;
	obs_output_t *m_recOutput = nullptr;
	Vertical *m_vertical = nullptr;
	obs_encoder_t *m_vvenc = nullptr, *m_recVVenc = nullptr;
	// Square 1:1 and portrait 4:5 pictures, built from the 9:16 one's framing.
	QMap<QString, Vertical *> m_formats;
	QMap<QString, obs_encoder_t *> m_fmtEnc;
	obs_output_t *m_recVOutput = nullptr;
	bool m_recordVertical = false;
	uint32_t m_recordTracks = 1;
	obs_encoder_t *m_trackAenc[6] = {};
	obs_output_t *m_replay = nullptr, *m_replayV = nullptr;
	int m_momentSec = 30;
	int m_momentAfter = 0;
	QString m_videoEncoderId; // HEVC 10-bit when the programme is HDR
	QString m_avcId;          // H.264: vertical, WebRTC and SDR copies
	bool m_hdr = false;
	obs_view_t *m_sdrView = nullptr;
	video_t *m_sdrVideo = nullptr;
	QMap<int, obs_encoder_t *> m_sdrEnc;
	video_t *sdrVideo();
	obs_encoder_t *sdrEncoderFor(const Destination &d);
	int m_videoKbps = 6000;
	bool m_streaming = false, m_recording = false;
	QElapsedTimer m_streamClock, m_recordClock;
	QString m_recordFolder, m_lastRecording;
	class QTimer *m_stats;
};
