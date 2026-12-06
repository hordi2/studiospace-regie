#pragma once
#include <QImage>
#include <QString>
#include <QVector>

// Cinema looks for the editing studio: realistic, clean film renderings, not
// colour filters. Each look is a colour transform written as a 33-point
// .cube LUT (usable by the live clut filter, the export and any other
// software such as DaVinci Resolve or Premiere).
//
// Every look follows the same film pipeline: white balance, a filmic tone
// curve with a soft toe and a rolled-off shoulder (highlights never clip
// hard), film density (saturated colours get a little deeper), less colour
// in the deepest shadows and brightest highlights, a discreet split tone,
// and skin protection: skin tones keep their natural warmth whatever the
// look does to the rest of the picture, and the detail of dark skin is kept
// in the shadows.
namespace cinelut {

struct Look {
	QString id;
	QString name;  // French, shown in the app (translated with T())
	QString blurb; // one line: when to use it
};

QVector<Look> looks();
QString nameOf(const QString &id);

// The look applied to one display colour (0..1 each).
void transform(const QString &id, double &r, double &g, double &b);

// The .cube file of a look, written on first use in the app's folder.
QString cubeFile(const QString &id);
// Writes the .cube to this path. Returns false if it cannot be written.
bool writeCube(const QString &id, const QString &path, int size = 33);

// The picture through the look's LUT (trilinear, as the app renders it),
// mixed with the original by amount (0..1).
QImage apply(const QImage &src, const QString &id, double amount = 1.0);

} // namespace cinelut
