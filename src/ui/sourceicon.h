#pragma once
#include <obs.h>
#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

// One drawn icon per kind of source (camera, phone, screen, text, photo,
// video, web page, microphone, sound…), a white pictogram on a coloured
// tile: the colour tells the family (blue = cameras, green = sound, red =
// video, orange = pictures, violet = text, teal = web), the pictogram the
// exact kind. Used on every line of the scene's source list.
namespace srcicon {
// "camera", "ipcam", "ndi", "phone", "guest", "screen", "window", "game",
// "video", "stream", "web", "photo", "slides", "text", "color", "mic",
// "speaker", "app", "music", "desk", "scene", "element", "source".
QString key(obs_source_t *src);
// The source's own colour for a colour source (invalid otherwise).
QColor swatch(obs_source_t *src);
QPixmap pixmap(const QString &key, int size, qreal dpr = 2.0, const QColor &swatch = QColor());
QPixmap pixmap(obs_source_t *src, int size, qreal dpr = 2.0);
QIcon icon(const QString &key, int size = 22);
QIcon icon(obs_source_t *src, int size = 22);
// Tests: every icon with its name, on one picture.
void sheet(const QString &path);
}
