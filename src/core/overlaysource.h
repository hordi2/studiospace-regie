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
// Thread-safe: copies the image (ARGB32 premultiplied, canvas size).
void setImage(obs_source_t *source, const QImage &image);
}
