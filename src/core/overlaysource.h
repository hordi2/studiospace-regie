#pragma once
#include <obs.h>
#include <QImage>

// A libobs source that shows a picture drawn by the app (QPainter), used for
// the habillage: name bars, verses, subtitles, logo. The picture can change
// every frame for animations; the GPU texture is updated on the next render.
namespace overlay_source {
void registerSource();
// Creates the source at canvas size. Release with obs_source_release.
obs_source_t *create(const char *name, uint32_t width, uint32_t height);
// Thread-safe. Keeps a shared copy of the image (no pixel copy: QImage shares
// its pixels until someone writes to them), uploaded at the next render.
void setImage(obs_source_t *source, const QImage &image);
// Whether a screen or an output drew this source in the last `ms` milliseconds.
bool drawnRecently(obs_source_t *source, int ms);
}
