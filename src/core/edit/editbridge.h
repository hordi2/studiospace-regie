#pragma once
#include "editproject.h"

// Bridges between the régie and the editing studio: a recording opens with
// its markers and subtitles, a "moment fort" becomes a clip ready to post.
namespace edit {

// A recording of the régie (.mkv) as a project: the file on V1 + A1, the
// markers of <rec>.reperes.json on the ruler, the subtitles of <rec>.srt.
// When the cameras were recorded too (<rec>.iso.json), the live is rebuilt
// as a multicam project: V1 follows the shots that went on air, each from
// its own camera file, and every cut can be changed afterwards.
Project fromRecording(const QString &recording, QString *error = nullptr);

// A live still being recorded: adds to the project what was recorded since
// it was opened (or last refreshed), keeping the editing already done.
// Returns the milliseconds added (0 = nothing new).
qint64 refreshFromRecording(Project &p, QString *error = nullptr);

// A slice [a, b) of a project as a project of its own (all tracks, the
// editing kept, multicam still switchable): a ★ moment becomes a sequence.
Project excerpt(const Project &p, qint64 a, qint64 b, const QString &name);
// The span of a ★ moment: some seconds before it, a few after.
constexpr qint64 kMomentBeforeMs = 20000, kMomentAfterMs = 10000;

// Where `other` starts in `master`'s time (ms), found by matching their
// sound (both carry the programme sound); `guessMs` = expected value.
// Returns guessMs when the sound cannot tell (silence).
qint64 syncByAudio(const QString &master, const QString &other, qint64 guessMs, bool *found = nullptr);

// What a "prêt à poster" clip carries.
struct PostOptions {
	QString format = "9:16";   // "9:16", "1:1", "4:5", "16:9"
	int shortSide = 1080;
	QString title;             // shown on the first seconds ("" = none)
	QString titleStyle = "pastille";
	bool logo = true;          // StudioSpace logo in a corner
	QString logoPath;          // "" = the app's logo
	QVector<SubLine> lines;    // what was said, in ms of the clip
	bool burnSubtitles = true;
	QString look;              // cinelut id, "" = none
};
// A clip (MP4 of a moment fort) arranged for a social network.
Project forPost(const QString &clip, const PostOptions &o, QString *error = nullptr);

// Removes the passages framed by two ✂ markers on every track and closes the
// gaps. Returns the number of passages removed.
int removeCutPassages(Project &p);

// "0:00 Début\n2:31 Chapitre 2…" for a YouTube description, from the chapter
// markers (a "Début" chapter at 0:00 is added when missing, as YouTube asks).
QString youtubeChapters(const QVector<Repere> &reperes, qint64 durationMs = 0);

// Subtitles from an .srt file.
QVector<SubLine> readSrt(const QString &path);

// The app's logo as a file the editor can read (written once).
QString logoFile();

} // namespace edit
