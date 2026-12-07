#pragma once
#include "editproject.h"
#include <QImage>
#include <functional>

// The editor's assistants (lot 3): what used to take an evening of cutting
// by hand, done in a few seconds and always shown before it is applied.
//
//  - silences and hesitations ("euh") found and cut,
//  - editing by the text: deleting words in the transcript cuts the film,
//  - animated subtitles (word by word) from the word timings,
//  - search in what is said, the markers and the titles,
//  - automatic angles for a live filmed with several cameras,
//  - a 9:16 version that keeps the person in the frame.
namespace edit {

struct Range {
	qint64 a = 0, b = 0;   // timeline ms, a < b
	QString why;           // "silence", "euh", "texte"
	qint64 length() const { return b - a; }
};

// --- Silences -------------------------------------------------------------------------

struct SilenceOptions {
	double thresholdDb = -40;   // quieter than this is silence (raised by itself over a noisy room)
	qint64 minMs = 700;         // shorter pauses are breathing, kept
	qint64 keepMs = 180;        // left on each side so cuts do not clip the words
	bool fillers = true;        // also the hesitations found in the transcript
};

// The quiet passages of the timeline (voices only: music tracks do not
// count), with the margins already taken off. Sorted, never overlapping.
QVector<Range> findSilences(const Project &p, const SilenceOptions &o,
			    const std::function<bool(double)> &progress = {});
// Hesitations ("euh", "heu", "hum", "bah"...) heard on the timeline.
QVector<Range> findFillers(const Project &p);
bool isFiller(const QString &word);
// Joins ranges that touch or overlap (and those closer than `gapMs`).
QVector<Range> mergeRanges(QVector<Range> r, qint64 gapMs = 0);

// Cuts these timeline passages out on every track and closes the gaps
// (ripple): clips, subtitles and markers after each one move back. Returns
// the time removed.
qint64 removeRanges(Project &p, QVector<Range> ranges);

// --- Transcript and editing by the text -----------------------------------------------

// A word heard on the timeline: where, and where it comes from.
struct TimelineWord {
	qint64 a = 0, b = 0;   // timeline ms
	QString text;
	QString clipId;        // the clip it is heard in
	QString mediaId;
	int index = -1;        // in the media's transcript
};
// Every word heard on the timeline, in order. Words come from the sound
// clips (or the pictures when no sound clip has a transcript); a word
// partly cut by an edit is kept when most of it is still there.
QVector<TimelineWord> timelineWords(const Project &p);
// The passages to cut to delete words [first, last] of timelineWords():
// from the end of the word before to the start of the word after, minus
// a breath so the cut stays natural.
QVector<Range> rangesForWords(const QVector<TimelineWord> &words, int first, int last);

// Lines with times (an .srt, the live's subtitles) → words, the time of a
// line shared out by the length of its words.
QVector<Word> wordsFromLines(const QVector<SubLine> &lines);
// The words of the live's subtitles put back in media time: a media's lines
// become its transcript (used when the recording has a .srt next to it).
void setTranscriptFromLines(Project &p, const QString &mediaId, const QVector<SubLine> &lines);

// Speech recognition of a whole media (16 kHz mono float pieces of up to
// 30 s go to `recognise`, which returns their words in ms from the piece's
// start). Returns the words in media ms. progress(0..1) false = stop.
using Recogniser = std::function<QVector<Word>(const float *pcm, size_t n)>;
QVector<Word> transcribeMedia(const Media &m, const Recogniser &recognise,
			      const std::function<bool(double)> &progress = {});

// --- Animated subtitles ---------------------------------------------------------------

// Subtitles from the words heard: short lines (at most `maxChars`, cut at
// pauses and punctuation), each with its word timings for the animation.
QVector<SubLine> subtitlesFromWords(const QVector<TimelineWord> &words, int maxChars = 32, qint64 maxMs = 3200);
// Subtitle styles: "bandeau", "contour" and the animated ones.
QVector<Named> subtitleStyles();
bool animatedSubtitleStyle(const QString &id);

// --- Search ---------------------------------------------------------------------------

struct SearchHit {
	qint64 ms = 0, endMs = 0; // timeline
	QString kind;             // "parole", "repere", "titre", "sous-titre", "media"
	QString text;             // what matched, with a little context
};
// Accents and case do not matter ("eglise" finds "Église"); several words
// must follow each other in what is said.
QVector<SearchHit> search(const Project &p, const QString &query, int maxHits = 200);
QString foldText(const QString &s); // lower case, no accents, no punctuation

// --- Automatic angles (multicam) ------------------------------------------------------

struct AngleOptions {
	QString pace = "normal";  // "calme", "normal", "vif"
	QString wideAngle;        // media id of the wide shot ("" = found by its name, else the first camera)
	int minShotMs = 3000, reactMs = 900, silenceMs = 6000, duoMs = 2500, maxShotMs = 0;
	double thresholdDb = -38;
	void applyPace();
};
struct AngleCut {
	qint64 ms = 0;
	QString mediaId;
	QString why;              // "voix", "large", "mouvement"
};
// Who speaks (the loudest camera microphone), else who moves, for every
// moment of [a, b): the angle to show, with the same rules as the live's
// automatic director. `mode` says which was used ("voix" / "mouvement").
QVector<AngleCut> planAngles(const Project &p, qint64 a, qint64 b, const AngleOptions &o, QString *mode = nullptr,
			     const std::function<bool(double)> &progress = {});
// Applies a plan to the multicam clips of V1. Returns the cuts made.
int applyAngles(Project &p, const QVector<AngleCut> &plan, qint64 a, qint64 b);

// --- 9:16 that follows the person -----------------------------------------------------

// Where the subject is across the picture (0..1), from skin tones, detail
// and motion; -1 when the picture has nothing to follow.
double subjectX(const QImage &frame, const QImage &previous = QImage());
// For every picture clip of V1, key frames that keep the subject in a
// vertical frame, as a camera operator would: still while the person stays
// in the middle, a smooth move when they leave it. The project must already
// be 9:16 (or 4:5, 1:1). Returns the clips reframed.
int autoReframe(Project &p, const std::function<bool(double)> &progress = {});
// The whole film as a new 9:16 project: reframed, subtitles burned in the
// "pop" style when there are words. The caller saves it.
Project verticalVersion(const Project &p, const std::function<bool(double)> &progress = {});

} // namespace edit
