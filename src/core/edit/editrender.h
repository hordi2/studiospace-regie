#pragma once
#include "editproject.h"
#include "editaudio.h"
#include <array>
#include <atomic>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QSharedPointer>
#include <functional>
#include <map>
#include <memory>

namespace edit {

class VideoReader;
class AudioReader;

// Draws the picture of a project at a time, the same way for the viewer and
// for the export: tracks V1 → V3, each clip graded (primaries + look as a 3D
// LUT, the look's spatial nodes, one power window), with its effects,
// transform, animation and transitions; then titles and burned subtitles.
//
// Not thread safe: the viewer and the export each own a Renderer (each keeps
// its own file readers, so reading stays sequential and fast).
class Renderer {
public:
	Renderer();
	~Renderer();
	// The picture at `ms`, at w×h (the project's canvas scaled; same aspect).
	QImage render(const Project &p, qint64 ms, int w, int h);
	// One clip alone, graded, at its own aspect (thumbnails, colour page).
	QImage clipFrame(const Project &p, const Clip &c, qint64 ms, int w, int h, bool graded = true);
	// A media's picture at a time (bin thumbnails).
	QImage mediaFrame(const Media &m, qint64 ms, int w, int h);
	void forget(); // closes all readers (project changed a lot)

	// Grading pieces, also used by the colour page.
	static void applyGrade(QImage &img, const Grade &g);
	static void applyWindow(QImage &img, const Window &w, bool showMask = false);
	static void applyQualifier(QImage &img, const Qualifier &q, bool showMask = false);
	// Chroma key: the matte (255 = kept) of a picture; removes the spill in place.
	static QImage keyMatte(QImage &img, const ChromaKey &k);
	static QImage withAlpha(const QImage &img, const QImage &alpha);
	// Scopes and shot match: mean and spread per channel of a picture.
	struct Stats {
		double mean[3] = {0, 0, 0}, sd[3] = {0, 0, 0};
	};
	static Stats stats(const QImage &img);
	static void applyEffects(QImage &img, const QVector<Effect> &fx, qint64 ms);
	static QImage blurred(const QImage &img, double radius);

private:
	struct Layer {
		QImage img;     // premultiplied ARGB, canvas size (or full RGB32 frame)
		bool opaque = false;
	};
	Layer clipLayer(const Project &p, const Clip &c, double ms, int w, int h);
	Layer trackLayer(const Project &p, int track, double ms, int w, int h);
	// crop (optional): the visible part, cut before grading so hidden pixels cost nothing.
	QImage sourcePicture(const Project &p, const Clip &c, double ms, int pw, int ph, QRect crop = QRect());
	QImage generated(const Project &p, const Clip &c, double ms, int w, int h);
	VideoReader *reader(const QString &path);
	QImage still(const QString &path);

	std::map<QString, std::unique_ptr<VideoReader>> m_readers;
	QHash<QString, QImage> m_stills;
	QHash<QString, QImage> m_stillsScaled; // photos already at the size asked (path|w|h)
	QImage stillAt(const QString &path, int w, int h, bool keepAspect);
	int m_depth = 0; // nested timelines being drawn
	QImage nestedPicture(const Project &p, const Clip &c, double ms, int w, int h);
};

// Mixes the sound of a project (A1-A3, volumes, fades, speed) into 48 kHz
// stereo float. Sequential reads are cheap; each clip keeps its reader.
class AudioMix {
public:
	AudioMix();
	~AudioMix();
	// Clips → their voice cleaning → tracks (EQ, compressor, fader, pan,
	// mute/solo) → ducking → master gain → limiter.
	void mix(const Project &p, qint64 startMs, int frames, float *out);
	void setLimiter(bool on) { m_limiter = on; }
	// Peak of the last block, per audio track (index track - kA1) and master
	// (0..1, linear). Safe to read from another thread.
	float trackPeak(int track) const;
	float masterPeak(int ch) const { return m_masterPeak[ch & 1].load(std::memory_order_relaxed); }
	float duckGain() const { return m_duckOut.load(std::memory_order_relaxed); }

private:
	AudioReader *reader(const QString &clipId, const QString &path);
	std::map<QString, std::unique_ptr<AudioReader>> m_readers;
	std::map<QString, std::unique_ptr<AudioMix>> m_nested; // nested timelines, by clip
	std::map<QString, std::unique_ptr<FxChain>> m_clipFx;
	std::map<int, std::unique_ptr<FxChain>> m_trackFx;
	int m_depth = 0;
	bool m_limiter = true;
	qint64 m_nextMs = -1000000;
	double m_voiceEnv = 0, m_duck = 1;
	std::array<std::atomic<float>, kMaxTracks> m_peak{};
	std::atomic<float> m_masterPeak[2] = {0.f, 0.f};
	std::atomic<float> m_duckOut{1.f};
};

// Transition picture: A (outgoing) to B (incoming) at progress 0..1. Both are
// canvas-size premultiplied ARGB.
QImage transitionFrame(const QString &id, const QImage &a, const QImage &b, double progress);

// Spreads work over all cores: fn(begin, end) on row ranges.
void parallelRows(int rows, const std::function<void(int, int)> &fn);

} // namespace edit
