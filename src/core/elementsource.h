#pragma once
#include <obs.h>
#include <QColor>
#include <QImage>
#include <QString>
#include <QVector>

// "Éléments" of a scene that OBS does not have built in: a clock, a
// countdown, a stopwatch, a shape, a gradient, a QR code, a scrolling text
// and an audio visualiser. One libobs source type ("studiospace_element")
// draws them with QPainter; its settings are saved with the project like any
// other source, so the element comes back as it was.
//
// Settings: "kind" (horloge, rebours, chrono, forme, degrade, qr, defilant,
// visualiseur) and, depending on it:
//   w, h            size of the picture in pixels
//   color, color2   ARGB colours (#AARRGGBB text)
//   bg              background colour of the pill ("" = none)
//   font            font family ("" = Sora), bold, italic
//   text            ticker text, countdown end message, label
//   format          clock: "HH:mm", "HH:mm:ss", "date"
//   target          countdown: "HH:mm" today, or a number of seconds
//   shape           rectangle, arrondi, cercle, triangle, ligne, fleche, etoile
//   radius, border  shape corners and outline (pixels)
//   angle           gradient direction in degrees
//   url             QR code text or address
//   speed           ticker pixels per second
//   audio           visualiser: name of the source it listens to
//   style           visualiser: barres, onde, cercle
namespace element {
void registerSource();
struct Kind {
	QString id, label, glyph, hint;
};
const QVector<Kind> &kinds();
// Default settings for a new element of this kind (the StudioSpace look).
obs_data_t *defaults(const QString &kind);
bool isElement(obs_source_t *src);
QString kindOf(obs_source_t *src);
QString label(const QString &kind);
// Draws one frame of the element (also used for the previews in the
// editor). t = seconds since the element appeared, levels = visualiser bars
// (0..1), empty for other kinds.
QImage draw(obs_data_t *settings, double t, const QVector<float> &levels = {});
// Countdown / stopwatch: start again from the beginning.
void restart(obs_source_t *src);
// Stopwatch: pause or go on.
void togglePause(obs_source_t *src);
}
