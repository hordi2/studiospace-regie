#pragma once
#include <QString>

struct obs_source;

// "Look" of one camera in the régie: one of the cinema LUTs (cinelut) or a
// .cube file, put on the camera's picture as the same "StudioSpace · LUT"
// filter the source settings use. It works for every camera, linked or not,
// and goes on air and into each camera's own recording.
namespace camlook {
// The look in use: a cinelut id, "file:<path>" for a .cube chosen by hand,
// or "" for none.
QString current(struct obs_source *src);
// Its name, for the bar and the phone.
QString label(const QString &look);
// Sets the look ("" removes it). amount 0..1.
void set(struct obs_source *src, const QString &look, double amount = 1.0);
} // namespace camlook
