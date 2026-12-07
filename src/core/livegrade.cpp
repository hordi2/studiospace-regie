#include "livegrade.h"
#include "appsettings.h"
#include "edit/edittrack.h"
#include "engine.h"
#include "gradefilter.h"
#include "ui/i18n.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <cmath>

namespace livegrade {

const char *kCameraFilter = "StudioSpace · Étalonnage";
const char *kAmbianceFilter = "StudioSpace · Ambiance commune";

// libobs applies a video filter's new settings at its next frame (on the
// graphics thread): wait a few frames before reading the picture again.
static void settle() { QThread::msleep(120); }

// Colour values of the grade filter (not the mask, not the camera match).
static const char *kColourKeys[] = {"exposure", "contrast", "highlights", "shadows", "whites", "blacks", "temperature",
				   "tint", "saturation", "vibrance", "hue", "lift_hue", "lift_amount", "lift_level",
				   "gamma_hue", "gamma_amount", "gamma_level", "gain_hue", "gain_amount", "gain_level",
				   "vignette", "vignette_size"};

static void copyColour(obs_data_t *from, obs_data_t *to)
{
	for (const char *k : kColourKeys)
		obs_data_set_double(to, k, obs_data_get_double(from, k));
}

obs_source_t *filterOf(obs_source_t *src, const char *name, bool create)
{
	if (!src)
		return nullptr;
	obs_source_t *f = obs_source_get_filter_by_name(src, name);
	if (f || !create)
		return f;
	f = obs_source_create_private(grade::kId, name, nullptr);
	if (!f)
		return nullptr;
	obs_source_filter_add(src, f);
	// The camera's correction first, the common ambiance after it.
	if (obs_source_t *amb = obs_source_get_filter_by_name(src, kAmbianceFilter)) {
		obs_source_filter_set_order(src, amb, OBS_ORDER_MOVE_BOTTOM);
		obs_source_release(amb);
	}
	return f;
}

void applyAmbiance(const QVector<obs_source_t *> &cams, obs_data_t *settings)
{
	for (obs_source_t *c : cams) {
		obs_source_t *f = filterOf(c, kAmbianceFilter, true);
		if (!f)
			continue;
		obs_data_t *d = obs_source_get_settings(f);
		copyColour(settings, d);
		obs_source_update(f, d);
		obs_data_release(d);
		obs_source_release(f);
	}
}

obs_data_t *currentAmbiance(const QVector<obs_source_t *> &cams)
{
	for (obs_source_t *c : cams)
		if (obs_source_t *f = filterOf(c, kAmbianceFilter, false)) {
			obs_data_t *d = obs_source_get_settings(f);
			obs_source_release(f);
			return d;
		}
	obs_data_t *d = obs_data_create();
	grade::resetColor(d);
	obs_data_set_double(d, "vignette_size", 0.55);
	return d;
}

void copyCorrection(obs_source_t *from, const QVector<obs_source_t *> &to)
{
	obs_source_t *src = filterOf(from, kCameraFilter, false);
	if (!src)
		return;
	obs_data_t *sd = obs_source_get_settings(src);
	for (obs_source_t *c : to) {
		if (c == from)
			continue;
		obs_source_t *f = filterOf(c, kCameraFilter, true);
		if (!f)
			continue;
		obs_data_t *d = obs_source_get_settings(f);
		copyColour(sd, d);
		for (const char *k : {"match_gain_r", "match_gain_g", "match_gain_b", "match_lift_r", "match_lift_g", "match_lift_b"})
			obs_data_set_double(d, k, obs_data_get_double(sd, k));
		obs_source_update(f, d);
		obs_data_release(d);
		obs_source_release(f);
	}
	obs_data_release(sd);
	obs_source_release(src);
}

QImage picture(Engine *engine, obs_source_t *src, int width, bool withAmbiance)
{
	const uint32_t w = obs_source_get_width(src), h = obs_source_get_height(src);
	if (!engine || !w || !h)
		return {};
	obs_source_t *amb = withAmbiance ? nullptr : filterOf(src, kAmbianceFilter, false);
	const bool was = amb && obs_source_enabled(amb);
	if (was)
		obs_source_set_enabled(amb, false);
	QImage img = engine->grabSource(src, w, h);
	if (was)
		obs_source_set_enabled(amb, true);
	if (amb)
		obs_source_release(amb);
	if (img.isNull())
		return img;
	return img.convertToFormat(QImage::Format_RGB32).scaledToWidth(width, Qt::SmoothTransformation);
}

// Mean colour distance between two pictures' statistics (0..1).
static double gap(const QImage &a, const QImage &b)
{
	double ga[3], la[3];
	edit::matchShot(a, b, ga, la); // gain/lift that would make a like b
	double d = 0;
	for (int c = 0; c < 3; ++c)
		d += std::abs(ga[c] - 1) * 0.5 + std::abs(la[c]);
	return d / 3;
}

bool matchCamera(Engine *engine, obs_source_t *ref, obs_source_t *cam, double *before, double *after)
{
	if (!ref || !cam || ref == cam)
		return false;
	obs_source_t *f = filterOf(cam, kCameraFilter, true);
	if (!f)
		return false;
	obs_data_t *d = obs_source_get_settings(f);
	grade::resetColor(d); // also the old match
	obs_source_update(f, d);
	settle();
	const QImage r = picture(engine, ref, 320, false);
	const QImage c = picture(engine, cam, 320, false);
	bool ok = !r.isNull() && !c.isNull();
	if (ok) {
		if (before)
			*before = gap(c, r);
		double g[3], l[3];
		edit::matchShot(c, r, g, l);
		const char *gk[3] = {"match_gain_r", "match_gain_g", "match_gain_b"};
		const char *lk[3] = {"match_lift_r", "match_lift_g", "match_lift_b"};
		for (int i = 0; i < 3; ++i) {
			obs_data_set_double(d, gk[i], std::clamp(g[i], 0.3, 3.0));
			obs_data_set_double(d, lk[i], std::clamp(l[i], -0.5, 0.5));
		}
		obs_source_update(f, d);
		if (after) {
			settle();
			const QImage c2 = picture(engine, cam, 320, false);
			*after = c2.isNull() ? -1 : gap(c2, r);
		}
	}
	obs_data_release(d);
	obs_source_release(f);
	return ok;
}

// --- Ambiances ----------------------------------------------------------------------------------

QVector<Ambiance> ambiances()
{
	QVector<Ambiance> v = {{"neutre", T("Neutre (les caméras telles quelles)")},
			       {"culte", T("Culte chaleureux")},
			       {"louange", T("Louange, concert (contrasté, vivant)")},
			       {"podcast", T("Podcast doux (peau naturelle)")},
			       {"cinema", T("Cinéma")},
			       {"eglise", T("Église lumineuse")},
			       {"nb", T("Noir et blanc")}};
	const QJsonObject saved = QJsonDocument::fromJson(appsettings::get("ambiances", "{}").toString().toUtf8()).object();
	for (auto it = saved.begin(); it != saved.end(); ++it)
		v.push_back({"perso:" + it.key(), it.key(), false});
	return v;
}

bool loadAmbiance(const QString &key, obs_data_t *s)
{
	if (key.startsWith("perso:")) {
		const QJsonObject saved = QJsonDocument::fromJson(appsettings::get("ambiances", "{}").toString().toUtf8()).object();
		const QJsonObject o = saved.value(key.mid(6)).toObject();
		if (o.isEmpty())
			return false;
		grade::resetColor(s);
		for (auto it = o.begin(); it != o.end(); ++it)
			obs_data_set_double(s, it.key().toUtf8().constData(), it.value().toDouble());
		return true;
	}
	auto set = [s](const char *k, double v) { obs_data_set_double(s, k, v); };
	if (key == "culte") {
		grade::applyLook(s, "chaud");
		set("exposure", 0.08);
		set("shadows", 0.1);
		set("vibrance", 0.15);
	} else if (key == "louange") {
		grade::applyLook(s, "contraste");
		set("saturation", 0.18);
		set("vignette", 0.25);
	} else if (key == "podcast") {
		grade::applyLook(s, "doux");
	} else if (key == "neutre" || key == "cinema" || key == "eglise" || key == "nb") {
		grade::applyLook(s, key);
	} else {
		return false;
	}
	grade::resetMatch(s);
	return true;
}

void saveAmbiance(const QString &label, obs_data_t *s)
{
	QJsonObject saved = QJsonDocument::fromJson(appsettings::get("ambiances", "{}").toString().toUtf8()).object();
	QJsonObject o;
	for (const char *k : kColourKeys)
		o[k] = obs_data_get_double(s, k);
	saved[label] = o;
	appsettings::set("ambiances", QString::fromUtf8(QJsonDocument(saved).toJson(QJsonDocument::Compact)));
}

void removeAmbiance(const QString &key)
{
	if (!key.startsWith("perso:"))
		return;
	QJsonObject saved = QJsonDocument::fromJson(appsettings::get("ambiances", "{}").toString().toUtf8()).object();
	saved.remove(key.mid(6));
	appsettings::set("ambiances", QString::fromUtf8(QJsonDocument(saved).toJson(QJsonDocument::Compact)));
}

} // namespace livegrade
