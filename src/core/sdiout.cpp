#include "sdiout.h"
#include "ui/i18n.h"
#include <cmath>
#include <cstring>

namespace sdiout {
static obs_output_t *g_out = nullptr;

static bool hasType()
{
	const char *t = nullptr;
	for (size_t i = 0; obs_enum_output_types(i, &t); ++i)
		if (strcmp(t, "decklink_output") == 0)
			return true;
	return false;
}

bool available(QString *why)
{
	if (!hasType()) {
		if (why)
			*why = T("Le module Blackmagic n'est pas dans cette version.");
		return false;
	}
	if (devices().isEmpty()) {
		if (why)
			*why = T("Aucune carte Blackmagic trouvée. Installez « Blackmagic Desktop Video » (gratuit), "
				 "branchez la carte, puis relancez StudioSpace.");
		return false;
	}
	return true;
}

QVector<Device> devices()
{
	QVector<Device> out;
	if (!hasType())
		return out;
	obs_properties_t *props = obs_get_output_properties("decklink_output");
	if (!props)
		return out;
	if (obs_property_t *p = obs_properties_get(props, "device_hash"))
		for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
			const char *h = obs_property_list_item_string(p, i);
			if (h && *h)
				out.push_back({QString::fromUtf8(obs_property_list_item_name(p, i)), QString::fromUtf8(h)});
		}
	obs_properties_destroy(props);
	return out;
}

// Card mode whose name matches the programme, e.g. "1080p50" or "1080p59.94".
static long long modeFor(obs_data_t *settings)
{
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	const double fps = ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 30.0;
	obs_properties_t *props = obs_get_output_properties("decklink_output");
	long long best = -1;
	if (props) {
		obs_property_t *dev = obs_properties_get(props, "device_hash");
		if (dev)
			obs_property_modified(dev, settings); // fills the modes of this card
		if (obs_property_t *p = obs_properties_get(props, "mode_id")) {
			double bestScore = 1e9;
			for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
				const QString name = QString::fromUtf8(obs_property_list_item_name(p, i));
				const int pi = name.indexOf('p');
				if (pi <= 0 || name.left(pi).toUInt() != ovi.output_height)
					continue;
				const double f = name.mid(pi + 1).section(' ', 0, 0).toDouble();
				const double score = std::fabs(f - fps);
				if (score < bestScore) {
					bestScore = score;
					best = obs_property_list_item_int(p, i);
				}
			}
		}
		obs_properties_destroy(props);
	}
	return best;
}

bool start(const QString &hash, QString *why)
{
	stop();
	if (!available(why))
		return false;
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "device_hash", hash.toUtf8().constData());
	const long long mode = modeFor(s);
	if (mode < 0) {
		obs_data_release(s);
		if (why)
			*why = T("Cette carte ne sait pas sortir le format du programme. Choisissez 1080p 25, 30, 50 ou 60 "
				 "images/s dans les réglages.");
		return false;
	}
	obs_data_set_int(s, "mode_id", mode);
	obs_data_set_bool(s, "auto_start", false);
	g_out = obs_output_create("decklink_output", "StudioSpace sortie SDI", s, nullptr);
	obs_data_release(s);
	if (!g_out || !obs_output_start(g_out)) {
		if (why) {
			const char *e = g_out ? obs_output_get_last_error(g_out) : nullptr;
			*why = e ? QString::fromUtf8(e) : T("La carte Blackmagic n'a pas démarré (déjà utilisée ?).");
		}
		obs_output_release(g_out);
		g_out = nullptr;
		return false;
	}
	return true;
}

void stop()
{
	if (!g_out)
		return;
	if (obs_output_active(g_out))
		obs_output_stop(g_out);
	obs_output_release(g_out);
	g_out = nullptr;
}

bool active() { return g_out && obs_output_active(g_out); }
}
