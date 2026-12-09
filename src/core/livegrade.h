#pragma once
#include <obs.h>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

class Engine;

// Colour of all the cameras during the live (DaVinci's "match then look"):
// each camera keeps its own correction ("StudioSpace · Étalonnage"), and one
// common ambiance ("StudioSpace · Ambiance commune") sits on top of every
// camera, so one change reaches them all at once.
namespace livegrade {
extern const char *kCameraFilter;   // per camera
extern const char *kAmbianceFilter; // the same on every camera

// The filter on a source (created when asked). Caller releases.
obs_source_t *filterOf(obs_source_t *src, const char *name, bool create);

// Sets the common ambiance on every camera (settings of the grade filter;
// masks are left out).
void applyAmbiance(const QVector<obs_source_t *> &cams, obs_data_t *settings);
// The ambiance settings in use (from the first camera that has one), or a
// new neutral object. Caller releases.
obs_data_t *currentAmbiance(const QVector<obs_source_t *> &cams);

// Copies one camera's colour correction to others (their masks kept).
void copyCorrection(obs_source_t *from, const QVector<obs_source_t *> &to);

// Makes `cam` look like `ref`: compares their pictures (without the common
// ambiance) and sets the camera's match. The camera's own colour settings
// go back to neutral. Returns the colour gap before and after (0..1), or
// false when a picture could not be read.
bool matchCamera(Engine *engine, obs_source_t *ref, obs_source_t *cam, double *before = nullptr, double *after = nullptr);

// Picture of a source as it goes on air, scaled to `width`; `withAmbiance`
// false leaves the common ambiance out.
QImage picture(Engine *engine, obs_source_t *src, int width, bool withAmbiance = true);

// Ambiances: built-in ones and those saved by the user.
struct Ambiance {
	QString key, label;
	bool builtIn = true;
};
QVector<Ambiance> ambiances();
// Fills `settings` with an ambiance; false when unknown.
bool loadAmbiance(const QString &key, obs_data_t *settings);
void saveAmbiance(const QString &label, obs_data_t *settings);
void removeAmbiance(const QString &key);
} // namespace livegrade
