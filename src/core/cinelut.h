#pragma once
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

// Cinema looks for the editing studio, built the way a colourist builds them
// in DaVinci Resolve: a chain of nodes, not a filter.
//
//  1. CST        display Rec.709 → scene linear → StudioSpace Log (a camera
//                log curve, like ARRI LogC), so the grade works on a film-like
//                scale with room in the highlights;
//  2. Balance    printer lights (offset) and exposure, in log;
//  3. Contrast   contrast and pivot in log, then log wheels (shadows,
//                mid-tones, highlights);
//  4. Curves     hue vs hue, hue vs saturation, luminance vs saturation
//                (skies, foliage, earth, skin);
//  5. Qualifier  skin isolated by hue, saturation and luminance: its own
//                warmth, density and light, so faces stay natural and alive;
//  6. Print      film print emulation back to Rec.709: soft toe, rolled-off
//                shoulder, channel crossover, subtractive density;
//  7. Windows    graduated sky, face light, vignette (spatial masks);
//  8. Finish     halation (red glow around highlights), bloom, film grain.
//
// Nodes 1-6 are pure colour: they are baked into the .cube LUT (33 points),
// used by the live filter, the export and other software. Nodes 7-8 depend
// on where a pixel is in the picture, which a LUT cannot store: they are
// kept with the look and rendered by the app.
namespace cinelut {

struct Look {
	QString id;
	QString name;  // French, shown in the app (translated with T())
	QString blurb; // one line: the mood
};

// Spatial nodes of a look (7-8).
struct Finish {
	double skyDarken = 0;      // graduated mask from the top: 0..1
	double skyHeight = 0.45;   // how far down the gradient reaches (0..1 of height)
	double skyTint[3] = {0, 0, 0};
	double faceLight = 0;      // soft ellipse that lifts the centre (subject)
	double vignette = 0;       // darkens the corners
	double halation = 0;       // red-orange glow around bright areas
	double bloom = 0;          // soft neutral glow of highlights
	double grain = 0;          // film grain strength
	bool isEmpty() const;
};

QVector<Look> looks();
QString nameOf(const QString &id);
Finish finishOf(const QString &id);
// The node chain of a look, in words (shown in the colour page).
QStringList nodesOf(const QString &id);

// Nodes 1-6 applied to one display colour (0..1 each).
void transform(const QString &id, double &r, double &g, double &b);

// The .cube file of a look, written on first use in the app's folder.
QString cubeFile(const QString &id);
bool writeCube(const QString &id, const QString &path, int size = 33);

// The whole look on a picture: LUT (trilinear, as the app renders it), then
// the spatial nodes; mixed with the original by amount (0..1).
QImage apply(const QImage &src, const QString &id, double amount = 1.0, bool withFinish = true);
QImage applyFinish(const QImage &src, const Finish &f, quint32 seed = 1);

} // namespace cinelut
