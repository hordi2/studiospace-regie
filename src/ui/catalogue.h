#pragma once
#include <QImage>
#include <QString>

class Habillage;

// Writes pictures of every ready-made look of the habillage (verses at the
// bottom, names, logos, tickers, room screens, speaker returns) and the frames
// of each verse animation into a folder, to show them before choosing (tests).
int writeCatalogue(Habillage *h, const QString &dir, const QImage &backdrop);

// Only the rich verse designs: one picture each, plus the frames of a short
// clip (entrance, then the decorations moving) in designs/clip/.
int writeDesigns(Habillage *h, const QString &dir, const QImage &backdrop);
