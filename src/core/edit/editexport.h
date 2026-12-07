#pragma once
#include "editproject.h"
#include <functional>

namespace edit {

// Renders a project into an MP4 file (H.264 + AAC), frame by frame, as fast
// as the computer allows: no real-time mix, the picture is drawn by the same
// Renderer as the viewer, on all cores, while a second thread encodes. The
// hardware encoder is used when there is one (VideoToolbox on Mac, NVENC /
// Quick Sync / AMF on Windows), x264 otherwise.
struct ExportSettings {
	QString path;
	QString codec = "h264";   // "h264" (.mp4), "h265" (.mp4, half the size), "prores" (.mov, ProRes 422 HQ for editing)
	bool gpu = true;          // the graphics card's encoder when there is one
	bool chapters = true;     // ✦ chapter markers written in the file
	double bitrateMbps = 0; // 0 = automatic from size and frame rate
	qint64 from = 0, to = -1; // part of the timeline (-1 = to the end)
};

struct ExportResult {
	bool ok = false;
	QString error;
	QString encoder;       // name of the video encoder used
	double seconds = 0;    // time the export took
	double realtime = 0;   // timeline duration / export time (2 = twice faster than real time)
	double loudness = 0;   // LUFS of the film after the loudness match (0 = not measured)
};

// progress(fraction) returns false to cancel.
// Encoders tried in order for a codec (graphics card first when gpu).
QStringList encoderCandidates(const QString &codec, bool gpu = true);
// File extension for a codec ("mp4" or "mov").
QString codecExtension(const QString &codec);
// YouTube chapters for the description ("00:00 Intro" lines), from the
// chapter markers; YouTube wants the first at 00:00, 3 or more, 10 s apart.
// Empty when there are not enough.
QString youtubeChapters(const Project &p);

ExportResult exportProject(const Project &p, const ExportSettings &s, const std::function<bool(double)> &progress = {});

// Encoder names tried, in order (first that opens wins).
QStringList videoEncoderCandidates();

} // namespace edit
