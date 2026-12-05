#include "sourcecatalog.h"
#include "ndi.h"
#include "ui/i18n.h"
#include <QDir>
#include <QHostAddress>
#include <QNetworkInterface>
#include <initializer_list>

namespace catalog {

static QString firstAvailable(std::initializer_list<const char *> ids)
{
	for (const char *id : ids)
		if (obs_source_get_display_name(id))
			return QString::fromUtf8(id);
	return {};
}

QVector<SourceCategory> categories()
{
	QVector<SourceCategory> list;

	SourceCategory cam{"camera", T("Caméra par câble"), T("USB, HDMI, carte de capture")};
	cam.sourceId = firstAvailable({"macos-avcapture", "av_capture_input_v2", "av_capture_input",
				       "dshow_input", "v4l2_input"});
	cam.deviceKey = cam.sourceId == "dshow_input" ? "video_device_id"
			: cam.sourceId == "v4l2_input" ? "device_id"
						       : "device";
	cam.missing = T("Aucun module caméra sur cette machine.");
	list << cam;

	SourceCategory ndi{"ndi", T("Caméra réseau NDI"), T("Détection automatique sur le réseau")};
	ndi.sourceId = ndi::available() ? "studiospace_ndi" : "";
	ndi.deviceKey = "ndi_source_name";
	ndi.missing = ndi::missingText();
	list << ndi;

	SourceCategory phone{"phone", T("Caméra téléphone"), T("Scannez le QR code, rien à installer, jusqu'en 4K")};
	phone.kind = SourceCategory::Guest;
	phone.sourceId = "studiospace_guest";
	phone.deviceKey = "room";
	list << phone;

	SourceCategory srt{"srt", T("Encodeur SRT"), T("Appli Larix, boîtier ou logiciel qui envoie en SRT")};
	srt.kind = SourceCategory::Network;
	srt.sourceId = firstAvailable({"ffmpeg_source"});
	srt.missing = T("Le module de lecture réseau manque.");
	list << srt;

	SourceCategory guest{"guest", T("Invité à distance"), T("Un lien, il se connecte depuis son navigateur")};
	guest.kind = SourceCategory::Guest;
	guest.sourceId = "studiospace_guest";
	guest.deviceKey = "room";
	guest.missing = T("Le module invités manque.");
	list << guest;

	SourceCategory media{"media", T("Média"), T("Vidéo, photo, musique")};
	media.kind = SourceCategory::File;
	media.sourceId = firstAvailable({"ffmpeg_source"});
	media.missing = T("Le module de lecture média manque.");
	list << media;

	SourceCategory screen{"screen", T("Écran d'ordinateur"), T("Diapos, navigateur, logiciel")};
	screen.sourceId = firstAvailable({"screen_capture", "display_capture", "monitor_capture",
					  "xshm_input_v2", "xshm_input"});
	screen.deviceKey = screen.sourceId == "monitor_capture" ? "monitor_id"
			   : screen.sourceId == "screen_capture"  ? "display_uuid"
			   : screen.sourceId.startsWith("xshm")   ? "screen"
								  : "display";
	screen.missing = T("Aucun module de capture d'écran sur cette machine.");
	list << screen;

	for (SourceCategory &c : list)
		if (c.kind != SourceCategory::Unavailable && c.sourceId.isEmpty())
			c.kind = SourceCategory::Unavailable;
	return list;
}

SourceCategory micCategory()
{
	SourceCategory mic{"mic", T("Micro"), T("Micro USB, carte son, console")};
	mic.sourceId = firstAvailable({"coreaudio_input_capture", "wasapi_input_capture", "pulse_input_capture",
				       "alsa_input_capture"});
	mic.deviceKey = "device_id";
	mic.missing = T("Aucun module audio sur cette machine.");
	if (mic.sourceId.isEmpty())
		mic.kind = SourceCategory::Unavailable;
	return mic;
}

QVector<SourceDevice> devices(const SourceCategory &c)
{
	QVector<SourceDevice> out;
	if (c.kind != SourceCategory::Devices || c.sourceId.isEmpty())
		return out;
#ifdef __linux__
	// The Linux V4L2 module crashes when asked for devices on a machine with none.
	if (c.sourceId == "v4l2_input" && QDir("/dev").entryList({"video*"}, QDir::System).isEmpty())
		return out;
#endif
	// Some inputs (Linux V4L2, others) only list devices for a real instance,
	// so a short-lived private source is created just to read its properties.
	obs_source_t *probe = obs_source_create_private(c.sourceId.toUtf8().constData(), "probe", nullptr);
	if (!probe)
		return out;
	obs_properties_t *props = obs_source_properties(probe);
	if (!props) {
		obs_source_release(probe);
		return out;
	}
	obs_property_t *p = obs_properties_get(props, c.deviceKey.toUtf8().constData());
	if (p && obs_property_get_type(p) == OBS_PROPERTY_LIST) {
		const auto fmt = obs_property_list_format(p);
		const size_t n = obs_property_list_item_count(p);
		for (size_t i = 0; i < n; ++i) {
			if (obs_property_list_item_disabled(p, i))
				continue;
			SourceDevice d;
			d.name = QString::fromUtf8(obs_property_list_item_name(p, i));
			if (fmt == OBS_COMBO_FORMAT_STRING)
				d.value = QString::fromUtf8(obs_property_list_item_string(p, i));
			else if (fmt == OBS_COMBO_FORMAT_INT)
				d.value = QString::number(obs_property_list_item_int(p, i));
			if (!d.name.isEmpty() && !d.value.isEmpty())
				out << d;
		}
	}
	obs_properties_destroy(props);
	obs_source_release(probe);
	return out;
}

// Hardware decoding on Mac (VideoToolbox) and Windows (D3D11VA); the Linux
// development build has no GPU decoder, so it decodes in software.
#ifdef __linux__
static constexpr bool kHwDecode = false;
#else
static constexpr bool kHwDecode = true;
#endif

obs_data_t *settingsFor(const SourceCategory &c, const QString &value)
{
	obs_data_t *d = obs_data_create();
	if (c.key == "media") {
		obs_data_set_string(d, "local_file", value.toUtf8().constData());
		obs_data_set_bool(d, "looping", true);
		obs_data_set_bool(d, "hw_decode", kHwDecode);
		obs_data_set_bool(d, "restart_on_activate", false);
	} else if (c.key == "srt") {
		const QString url = QString("srt://0.0.0.0:%1?mode=listener&latency=120000").arg(value);
		obs_data_set_bool(d, "is_local_file", false);
		obs_data_set_string(d, "input", url.toUtf8().constData());
		obs_data_set_string(d, "input_format", "mpegts");
		obs_data_set_bool(d, "hw_decode", kHwDecode);
		obs_data_set_bool(d, "clear_on_media_end", false);
		obs_data_set_int(d, "reconnect_delay_sec", 2);
	} else if (c.key == "phone" || c.key == "guest") {
		obs_data_set_string(d, "room", value.toUtf8().constData());
		obs_data_set_string(d, "mode", c.key == "phone" ? "camera" : "guest");
	} else if (!c.deviceKey.isEmpty()) {
		bool isInt = false;
		const long long n = value.toLongLong(&isInt);
		if (isInt && (c.deviceKey == "monitor_id" || c.deviceKey == "screen" || c.deviceKey == "display"))
			obs_data_set_int(d, c.deviceKey.toUtf8().constData(), n);
		else
			obs_data_set_string(d, c.deviceKey.toUtf8().constData(), value.toUtf8().constData());
		if (c.sourceId == "dshow_input")
			obs_data_set_bool(d, "active", true);
	}
	return d;
}

QString phoneUrl(int port)
{
	QString ip = "127.0.0.1";
	for (const QHostAddress &a : QNetworkInterface::allAddresses())
		if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback()) {
			ip = a.toString();
			break;
		}
	return QString("srt://%1:%2").arg(ip).arg(port);
}
}
