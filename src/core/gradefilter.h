#pragma once
#include <obs.h>
#include <QString>
#include <QVector>

// "studiospace_grade": StudioSpace's own picture filter, applied live on any
// source (camera, phone, media). One pass on the GPU does:
//  - light: exposure, contrast, highlights, shadows, whites, blacks;
//  - colour: temperature, tint, saturation, vibrance, hue;
//  - colour wheels: lift (shadows), gamma (midtones), gain (highlights);
//  - vignette;
//  - mask: rectangle or ellipse, position, size, rounded corners, soft edge,
//    inverted or not (what is outside becomes transparent).
// Settings are plain numbers in the source's filter settings, so they are
// saved with the project like any libobs filter.
namespace grade {
constexpr const char *kId = "studiospace_grade";
void registerFilter();

// Ready-made looks (settings to merge into the filter).
struct Look {
	QString key;
	QString label;
};
QVector<Look> looks();
void applyLook(obs_data_t *settings, const QString &key);
// Every grading value back to neutral (the mask is kept).
void resetColor(obs_data_t *settings);
// Camera match back to none (gain 1, lift 0).
void resetMatch(obs_data_t *settings);
}
