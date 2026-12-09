#include "camlook.h"
#include "cinelut.h"
#include "ui/i18n.h"
#include <obs.h>
#include <QFileInfo>

namespace {
const char *kFilter = "StudioSpace · LUT";
const char *kAmbiance = "StudioSpace · Ambiance commune";
} // namespace

namespace camlook {

QString current(obs_source_t *src)
{
	if (!src)
		return {};
	obs_source_t *f = obs_source_get_filter_by_name(src, kFilter);
	if (!f)
		return {};
	obs_data_t *d = obs_source_get_settings(f);
	QString look = QString::fromUtf8(obs_data_get_string(d, "studiospace_look"));
	const QString path = QString::fromUtf8(obs_data_get_string(d, "image_path"));
	obs_data_release(d);
	obs_source_release(f);
	if (look.isEmpty() && !path.isEmpty())
		look = "file:" + path; // set in the source settings
	return look;
}

QString label(const QString &look)
{
	if (look.isEmpty())
		return T("Aucun");
	if (look.startsWith("file:"))
		return QFileInfo(look.mid(5)).completeBaseName();
	return T(cinelut::nameOf(look).toUtf8().constData());
}

void set(obs_source_t *src, const QString &look, double amount)
{
	if (!src)
		return;
	obs_source_t *f = obs_source_get_filter_by_name(src, kFilter);
	if (look.isEmpty()) {
		if (f) {
			obs_source_filter_remove(src, f);
			obs_source_release(f);
		}
		return;
	}
	const QString path = look.startsWith("file:") ? look.mid(5) : cinelut::cubeFile(look);
	if (path.isEmpty()) {
		if (f)
			obs_source_release(f);
		return;
	}
	if (!f) {
		f = obs_source_create_private("clut_filter", kFilter, nullptr);
		if (!f)
			return;
		obs_source_filter_add(src, f);
		if (obs_source_t *amb = obs_source_get_filter_by_name(src, kAmbiance)) {
			obs_source_filter_set_order(src, amb, OBS_ORDER_MOVE_BOTTOM);
			obs_source_release(amb);
		}
	}
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "image_path", path.toUtf8().constData());
	obs_data_set_double(d, "clut_amount", amount);
	obs_data_set_string(d, "studiospace_look", look.toUtf8().constData());
	obs_source_update(f, d);
	obs_data_release(d);
	obs_source_release(f);
}

} // namespace camlook
