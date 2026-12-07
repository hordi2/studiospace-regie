#pragma once
#include "editproject.h"
#include <QImage>
#include <functional>

namespace edit {

// Tracking (DaVinci's tracker, simply): follows what is under a clip's
// window from `fromLocal` (ms in the clip) to the end (dir 1) or the start
// (dir -1), by matching a small picture patch frame after frame. Returns the
// points to put in Window::track (merged with what was tracked before).
// progress(0..1) returns false to stop.
QVector<Window::TrackPoint> trackWindow(const Project &p, const Clip &c, qint64 fromLocal, int dir,
					const std::function<bool(double)> &progress = {});

// Stabilisation: measures the camera's shake through the whole clip (steps
// between pictures, from several patches, so people moving do not count).
QVector<Stabilize::Point> measureShake(const Project &p, const Clip &c, const std::function<bool(double)> &progress = {});

// Shot match: per channel gain and lift so that picture `shot` looks like
// `reference` (same mean and spread).
void matchShot(const QImage &shot, const QImage &reference, double gain[3], double lift[3]);

// Finds the best place of `patch` (grey, 8 bits) in `frame` around `guess`
// within `radius` pixels; returns the top-left corner. Exposed for tests.
QPoint findPatch(const QImage &frame, const QImage &patch, QPoint guess, int radius);

} // namespace edit
