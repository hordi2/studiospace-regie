#pragma once
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QMap>

// The editing studio's project: a multitrack timeline, in the spirit of
// DaVinci Resolve. Three video tracks (V1 at the bottom, V3 on top), three
// audio tracks (A1-A3). Everything is in milliseconds of the timeline.
//
// A clip shows a slice [in, out) of a media file, starting at `start` on the
// timeline, at a speed (slow motion < 1, fast > 1, reverse). It carries its
// own colour grade (look + primaries + one window), effects, a transform
// (position, size, rotation, opacity, optionally animated from start to end),
// entrance/exit animations and the transition that opens it.
//
// Clips that are not media: "titre" (text with a style), "intro" (a
// StudioSpace intro: logo, title and subtitle, all editable), "couleur"
// (a solid colour or gradient plate).
namespace edit {

// Tracks: V1, V2, ... are 0, 1, ...; A1, A2, ... are kA1, kA1 + 1, ...
// As many as needed (up to kMaxTracks of each), like DaVinci.
enum { kA1 = 100, kMaxTracks = 99, kDefaultTracks = 3 };
inline bool isVideoTrack(int t) { return t >= 0 && t < kMaxTracks; }
inline bool isAudioTrack(int t) { return t >= kA1 && t < kA1 + kMaxTracks; }
inline QString trackName(int t) { return isAudioTrack(t) ? QString("A%1").arg(t - kA1 + 1) : QString("V%1").arg(t + 1); }

struct Media {
	enum Kind { Video, Audio, Image };
	QString id;
	QString path;
	Kind kind = Video;
	qint64 durationMs = 0; // images: 0 (any length)
	int width = 0, height = 0;
	double fps = 0;
	bool hasAudio = false;
	// Multicam: time of the programme recording at which this file starts
	// (a camera file of the régie starts a little after the programme).
	qint64 syncMs = 0;
	QString name() const;
};

struct Transform {
	double x = 0, y = 0;  // offset, in fractions of the frame (0 = centred)
	double scale = 1;     // 1 = fills the frame
	double rotation = 0;  // degrees
	double opacity = 1;
	bool operator==(const Transform &o) const;
};

struct Grade {
	QString look;                      // cinelut id, "" = none
	double lookAmount = 1;             // 0..1
	double exposure = 0;               // stops, -2..2
	double contrast = 0;               // -1..1
	double saturation = 0;             // -1..1
	double temperature = 0;            // -1 (blue) .. 1 (amber)
	double tint = 0;                   // -1 (green) .. 1 (magenta)
	double lift[3] = {0, 0, 0};        // colour wheels, -0.2..0.2 per channel
	double gamma[3] = {0, 0, 0};
	double gain[3] = {0, 0, 0};
	double finish = 1;                 // strength of the look's spatial nodes (sky, halo, grain)
	// Custom curves (display space): 0 = all channels, 1 R, 2 G, 3 B.
	// Points in 0..1, sorted by x; empty = straight line.
	QVector<QPointF> curves[4];
	// Shot match: per channel, out = in * gain + lift (set by "Égaliser").
	double matchGain[3] = {1, 1, 1};
	double matchLift[3] = {0, 0, 0};
	bool hasCurves() const;
	bool isNeutral() const;
	QString key() const;               // identifies the colour transform (LUT cache)
};

// A power window: a shape on the picture with its own correction inside
// (or outside when inverted). "degrade" is a graduated filter (sky).
struct Window {
	QString shape;                     // "", "ellipse", "rectangle", "degrade"
	double cx = 0.5, cy = 0.5;         // centre (fractions)
	double w = 0.5, h = 0.6;           // size (fractions)
	double angle = 0;                  // degrees
	double feather = 0.35;             // softness 0..1
	bool invert = false;
	double exposure = 0, saturation = 0, warmth = 0; // correction inside, -1..1
	double blur = 0;                                 // 0..1 (blur inside: background blur when inverted)
	// Tracking: where the shape's centre goes during the clip (local ms).
	struct TrackPoint {
		qint64 t = 0;
		double cx = 0.5, cy = 0.5;
	};
	QVector<TrackPoint> track;
	bool active() const { return !shape.isEmpty(); }
	Window at(double local) const; // the shape moved to where the tracking says
};

// HSL qualifier (DaVinci's secondary): picks a colour range (skin, sky, a
// jersey) and corrects only there.
struct Qualifier {
	bool on = false;
	double hue = 25, hueWidth = 30;   // degrees: centre and half width
	double satMin = 0.15, satMax = 1; // 0..1
	double lumMin = 0.1, lumMax = 0.95;
	double softness = 0.5;            // 0..1
	bool invert = false;
	double exposure = 0, saturation = 0, hueShift = 0, warmth = 0; // correction, -1..1 (hueShift: ±60°)
	double maskAt(double h, double s, double l) const; // 0..1
};
double curveAt(const QVector<QPointF> &pts, double x); // smooth monotone curve through the points

// Chroma key (green or blue screen): the key colour becomes transparent so
// the tracks below show through.
struct ChromaKey {
	bool on = false;
	QString color = "#00b140";  // the screen's colour
	double tolerance = 0.30;    // 0..1: how far from the colour still counts as screen
	double softness = 0.15;     // 0..1: soft edges (hair)
	double spill = 0.6;         // 0..1: removes the green (or blue) cast on the person
	double alphaAt(double cb, double cr, double kcb, double kcr) const; // 0 screen .. 1 kept
};

// Stabilisation: the shake measured once ("Analyser"), smoothed, and
// cancelled at playback; a small zoom hides the moving borders.
struct Stabilize {
	bool on = false;
	double smooth = 0.6;        // 0..1: how calm the camera becomes
	double zoom = 1.06;         // 1..1.3
	struct Point {
		qint64 t = 0;
		double dx = 0, dy = 0;  // correction, fraction of the picture
		double rot = 0;         // degrees
	};
	QVector<Point> motion;      // measured camera steps (kept to re-smooth without measuring again)
	QVector<Point> path;        // corrections used at playback
	Point at(double local) const;
};
// Raw camera motion (each step since the previous, fractions and degrees)
// → corrections that keep only the slow moves.
QVector<Stabilize::Point> stabilizePath(const QVector<Stabilize::Point> &motion, double smooth);

// Sound processing (DaVinci's Fairlight, simply), for a clip or a track.
struct AudioFx {
	double low = 0, mid = 0, high = 0;   // EQ in dB (-12..+12): 100 Hz shelf, bell at midHz, 8 kHz shelf
	double midHz = 2500;
	bool rumble = false;                 // cuts below 80 Hz (wind, table, air conditioning)
	double denoise = 0;                  // 0..1: background noise lowered between words
	double comp = 0;                     // 0..1: compressor (even voice level), 0 = off
	bool isNeutral() const { return low == 0 && mid == 0 && high == 0 && !rumble && denoise <= 0 && comp <= 0; }
};

// One audio track of the mixer.
struct TrackMix {
	double gainDb = 0;                   // fader, -60..+12
	double pan = 0;                      // -1 left .. +1 right
	bool mute = false, solo = false;
	QString role;                        // "voix", "musique", "effets"; empty = by track (A2 music)
	AudioFx fx;
};

// The master bus: ducking and loudness.
struct MasterMix {
	bool duck = true;                    // music lowers by itself under voices
	double duckDb = -12;
	double target = -14;                 // LUFS: -14 YouTube / Spotify, -16 podcasts, -23 TV
	bool normalize = true;               // export at the target loudness
	double gainDb = 0;                   // set by the loudness match
};

// A key frame: at `t` ms from the clip's start, the picture has this
// transform and (when volume >= 0) the sound this level. Between two keys the
// values move along the curve of the first one.
struct Keyframe {
	qint64 t = 0;
	Transform xf;
	double volume = -1;          // -1 = this key does not set the sound
	QString ease = "doux";       // "lineaire", "doux", "entree", "sortie", "rebond"
};

struct Effect {
	QString id;          // see effectIds()
	double amount = 0.5; // 0..1
};

struct Clip {
	QString id;
	QString kind = "media";   // "media", "titre", "intro", "couleur"
	QString mediaId;
	int track = 0;            // 0-2 video V1-V3, 3-5 audio A1-A3
	qint64 start = 0;         // on the timeline
	qint64 in = 0, out = 0;   // in the media (ms); for generated clips: out - in = length
	double speed = 1;         // 0.1 .. 8
	bool reverse = false;
	bool smoothSlow = true;   // blend frames in slow motion
	QString link;             // a video clip and its sound share the same link
	bool multicam = false;    // a shot of the live: its angle can be changed (keys 1-9)

	// Picture.
	Transform xf;             // at the start of the clip
	Transform xfEnd;          // at the end, when animated (Ken Burns, moves)
	bool animated = false;
	QString sequence;         // kind "sequence": the timeline shown (nesting)
	QVector<Keyframe> keys;   // key frames (sorted by t); when there are, they drive the picture
	Grade grade;
	Window window;
	Qualifier qualifier;
	ChromaKey key;
	Stabilize stab;
	QVector<Effect> effects;
	QString transition;       // opens the clip, over the cut with the previous clip on the same track
	qint64 transitionMs = 0;
	QString animIn, animOut;  // entrance / exit animations
	qint64 animInMs = 600, animOutMs = 500;

	// Sound.
	double volume = 1;        // 0..2
	qint64 fadeIn = 0, fadeOut = 0;
	bool muted = false;
	AudioFx fx;               // voice cleaning of this clip

	// Generated clips.
	QString text, subtext;
	QString style;            // title style / intro template
	QString color = "#0d1b4c", color2 = "#2a5bd7", textColor = "#ffffff";

	qint64 sourceLength() const { return out - in; }
	qint64 length() const;    // on the timeline (speed applied)
	qint64 end() const { return start + length(); }
	// Media time shown at a timeline time (speed and reverse applied).
	double sourceAt(double timelineMs) const;
	// Picture and sound at `local` ms from the clip's start (key frames,
	// else the start → end animation, else the fixed values).
	Transform transformAt(double local) const;
	double volumeAt(double local) const;
	// Adds or replaces the key at `t` (within half a frame). Returns its index.
	int setKey(const Keyframe &k);
	int keyAt(qint64 t, qint64 tolerance = 20) const;
};

// A word heard, with its times (ms of the media for a transcript, of the
// timeline for subtitles).
struct Word {
	qint64 a = 0, b = 0;
	QString text;
};

struct SubLine {
	qint64 a = 0, b = 0;
	QString text;
	QVector<Word> words;   // word timings (timeline ms) for animated subtitles; may be empty
};

// A marker set in the régie during the live (★ moment, ✂ cut, chapter), in
// timeline ms. Two ✂ in a row frame a passage to remove.
struct Repere {
	qint64 ms = 0;
	QString kind;  // "moment", "couper", "chapitre"
	QString title;
};

struct Named {
	QString id;
	QString name;
};

// A timeline of the project that is not the one open (DaVinci keeps
// several in one project: the long cut, the 9:16 cut, a teaser...).
struct Timeline {
	QString id, name;
	QVector<Clip> clips;
	QVector<SubLine> subtitles;
	QVector<Repere> reperes;
	int videoTracks = kDefaultTracks, audioTracks = kDefaultTracks;
};

struct Project {
	QString name;
	int width = 1920, height = 1080; // canvas = export picture
	double fps = 30;
	QString format = "16:9";         // "16:9", "9:16", "1:1", "4:5"
	QVector<Media> media;
	QVector<Clip> clips;
	QVector<SubLine> subtitles;
	QVector<Repere> reperes;
	bool burnSubtitles = false;
	QString subtitleStyle = "bandeau";
	// What is said in each media (speech recognition or the live's
	// subtitles), by media id, in media ms: text-based editing and search.
	QMap<QString, QVector<Word>> transcripts;
	// Tracks shown (at least the ones used).
	int videoTracks = kDefaultTracks, audioTracks = kDefaultTracks;
	void fitTracks();                  // grows the counts to the tracks used
	bool addTrack(bool audio);
	bool removeLastTrack(bool audio);  // only when it is empty and not the first

	// Timelines: the open one is clips/subtitles/reperes above; the others
	// wait in `timelines`. Media are shared.
	QString timelineId = "t1", timelineName = "Montage principal";
	QVector<Timeline> timelines;
	// Mixer (shared by the timelines): audio tracks by number (kA1...), master.
	QMap<int, TrackMix> mixer;
	MasterMix master;
	TrackMix trackMix(int track) const { return mixer.value(track); }
	QString trackRole(int track) const;   // the role, the default filled in
	QVector<Named> timelineList() const;          // all, the open one included
	QString addTimeline(const QString &name, bool copyOpen); // returns its id (not opened)
	bool openTimeline(const QString &id);
	bool renameTimeline(const QString &id, const QString &name);
	bool removeTimeline(const QString &id);       // not the open one, nor one nested somewhere
	QString timelineNameOf(const QString &id) const;
	// The project as it would be with that timeline open (cheap: data is shared).
	Project withTimeline(const QString &id) const;
	qint64 timelineDuration(const QString &id) const;
	// True when putting timeline `id` inside the open one would loop.
	bool wouldLoop(const QString &id) const;
	// Nesting (compound clip): a timeline as one clip on `track` (V), with
	// its sound linked on A1 when it has some. Returns the picture clip.
	QString addSequence(const QString &timelineId, int track, qint64 start = -1);
	// Everything between a and b (all tracks) goes into a new timeline,
	// replaced here by one nested clip. Returns the new timeline's id.
	QString nest(qint64 a, qint64 b, const QString &name);
	// Pro trims (DaVinci's trim mode). They act on a clip and its linked
	// sound, stop at the ends of the media, and return false when nothing moved.
	// Roll: the cut between the clip and the one before it moves to `cutAt`.
	bool roll(const QString &clipId, qint64 cutAt);
	// Ripple: the head (or tail) edge goes to `edgeAt`, the clip keeps its
	// place and everything after it on every track follows (no gap).
	bool ripple(const QString &clipId, bool head, qint64 edgeAt);
	// Slip: same place and length on the timeline, other part of the media.
	bool slip(const QString &clipId, qint64 sourceDelta);
	// Slide: the clip moves, its neighbours lengthen or shorten to follow.
	bool slide(const QString &clipId, qint64 delta);
	// Three-point editing: [in, out) of a media at `at` on `track`. Insert
	// pushes what follows; overwrite replaces what is there. Returns the clip.
	QString placeEdit(const QString &mediaId, qint64 in, qint64 out, int track, qint64 at, bool insert);
	// Closest edit point (clip edge, marker, 0) to `ms` within `range` ms
	// (magnetic timeline); returns ms itself when none is close.
	qint64 snapPoint(qint64 ms, qint64 range, const QString &ignoreLink = {}) const;

	// Multicam (a live recorded camera by camera): the programme file and
	// the camera files, in the order of the keys 1-9.
	QString programMedia;
	QStringList angles;
	// The régie recording this project comes from ("" = none): while the
	// live goes on, "Actualiser" adds what was recorded since.
	QString recording;

	bool multicam() const { return !angles.isEmpty(); }
	// Shows another angle (a camera, or the programme) in a multicam clip,
	// at the same moment of the live. Returns false when the angle has no
	// picture there.
	bool switchAngle(const QString &clipId, const QString &mediaId);
	// Live switching: cuts the multicam clip of V1 under `at` and shows the
	// angle from there. Returns the id of the clip that now shows it.
	QString cutToAngle(qint64 at, const QString &mediaId);
	// The multicam clip of V1 under a timeline time ("" when none).
	QString multicamClipAt(qint64 at) const;
	// Name of an angle for the buttons ("Programme", "Caméra 2 · Grace").
	QString angleName(const QString &mediaId) const;

	qint64 duration() const;
	const Media *mediaById(const QString &id) const;
	Clip *clipById(const QString &id);
	const Clip *clipById(const QString &id) const;
	QVector<int> clipsOnTrack(int track) const; // indices, sorted by start
	// The clip just before / after a clip on its track (-1 when none, or not touching).
	int previousOnTrack(int index) const;
	int nextOnTrack(int index) const;
	QString newId(const QString &prefix) const;

	// Adds a media file to the bin (probes it). Returns its id, "" when unreadable.
	QString importMedia(const QString &path, QString *error = nullptr);
	// Puts a media on the timeline at `start` (end of the track when < 0).
	// A video with sound gets its linked audio clip on A1. Returns the clip id.
	QString addToTimeline(const QString &mediaId, int track, qint64 start = -1);

	// Editing operations.
	bool split(const QString &clipId, qint64 at);          // razor
	void remove(const QString &clipId, bool ripple);       // and its linked clip
	void setSpeed(const QString &clipId, double speed);    // keeps the start, recomputes the length
	void setFormat(const QString &format, int shortSide);  // canvas size from format + quality
	static QStringList formats();

	QJsonObject toJson() const;
	static Project fromJson(const QJsonObject &o);
	bool save(const QString &path) const;
	static Project load(const QString &path, bool *ok = nullptr);
};

// Catalogues, French names shown in the app (translated with T()).
QVector<Named> transitionIds();
QVector<Named> effectIds();
QVector<Named> animationIds();
QVector<Named> titleStyles();
QVector<Named> introTemplates();
QString nameIn(const QVector<Named> &list, const QString &id);
QVector<Named> easeIds();
double ease(const QString &id, double t); // 0..1 → 0..1 along the curve

// Probes a file (duration, size, fps, sound) with FFmpeg.
bool probe(const QString &path, Media &m, QString *error = nullptr);

} // namespace edit
