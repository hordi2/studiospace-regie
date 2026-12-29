#include "sourcecatalog.h"
#include "platform.h"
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

	SourceCategory sdi{"decklink", T("Carte Blackmagic (SDI / HDMI)"),
			   T("DeckLink, UltraStudio, Intensity : caméras de plateau en SDI")};
	sdi.sourceId = firstAvailable({"decklink-input"});
	sdi.deviceKey = "device_hash";
	sdi.missing = T("Installez « Blackmagic Desktop Video » (gratuit, site de Blackmagic), puis relancez.");
	list << sdi;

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

	SourceCategory micphone{"micphone", T("Micro sans fil (téléphone)"), T("Un téléphone devient un micro-cravate, par QR code")};
	micphone.kind = SourceCategory::Guest;
	micphone.sourceId = "studiospace_guest";
	micphone.deviceKey = "room";
	list << micphone;

	SourceCategory srt{"srt", T("Encodeur SRT"), T("Appli Larix, boîtier ou logiciel qui envoie en SRT")};
	srt.kind = SourceCategory::Network;
	srt.sourceId = firstAvailable({"ffmpeg_source"});
	srt.missing = T("Le module de lecture réseau manque.");
	list << srt;

	// OBS Studio or vMix sends its programme to the régie, as a shot.
	SourceCategory obs{"obs", T("OBS Studio ou vMix"), T("Leur image arrive ici comme un plan, en RTMP ou en SRT")};
	obs.kind = SourceCategory::Network;
	obs.sourceId = firstAvailable({"ffmpeg_source"});
	obs.missing = T("Le module de lecture réseau manque.");
	list << obs;

	// Any other software on this computer or the network (OBS, vMix, Zoom,
	// Ecamm, an app) sends to the régie as if it were YouTube.
	SourceCategory soft{"software", T("Autre logiciel (RTMP)"), T("OBS, vMix, Zoom, appli mobile : il envoie ici comme vers YouTube")};
	soft.kind = SourceCategory::Network;
	soft.sourceId = firstAvailable({"ffmpeg_source"});
	soft.missing = T("Le module de lecture réseau manque.");
	list << soft;

	SourceCategory link{"link", T("Lien vidéo"), T("Adresse d'une vidéo ou d'un direct : .mp4, .m3u8, rtmp, srt")};
	link.kind = SourceCategory::Link;
	link.sourceId = firstAvailable({"ffmpeg_source"});
	link.missing = T("Le module de lecture réseau manque.");
	list << link;

	SourceCategory ipcam{"ipcam", T("Caméra IP"), T("Caméra de surveillance ou caméra réseau en RTSP")};
	ipcam.kind = SourceCategory::Link;
	ipcam.sourceId = firstAvailable({"ffmpeg_source"});
	ipcam.missing = T("Le module de lecture réseau manque.");
	list << ipcam;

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

	// One window only (PowerPoint, Keynote, a browser, any software), even when
	// it is behind other windows.
	SourceCategory window{"window", T("Fenêtre d'un logiciel"), T("PowerPoint, Keynote, navigateur, n'importe quel logiciel")};
	window.sourceId = firstAvailable({"screen_capture", "window_capture", "xcomposite_input"});
	window.deviceKey = window.sourceId == "screen_capture"	   ? "window"
			   : window.sourceId == "xcomposite_input" ? "capture_window"
								   : "window";
	window.missing = T("Aucun module de capture de fenêtre sur cette machine.");
	list << window;

	// Mac: every window of one application at once (Keynote and its presenter
	// window, a browser and its pop-ups), like OBS « Capture d'écran » → Application.
	if (window.sourceId == "screen_capture") {
		SourceCategory app{"app", T("Application entière (Mac)"), T("Toutes les fenêtres d'un logiciel, même quand elles changent")};
		app.sourceId = "screen_capture";
		app.deviceKey = "application";
		list << app;
	}

	// Windows: games and full-screen software (faster than a window capture).
	SourceCategory game{"game", T("Capture de jeu (Windows)"), T("Jeu, logiciel en plein écran, ProPresenter ou EasyWorship en plein écran")};
	game.sourceId = firstAvailable({"game_capture"});
	game.deviceKey = "window";
	if (!game.sourceId.isEmpty())
		list << game;

	// Mac: Syphon, the picture of ProPresenter, Resolume, VDMX, Millumin… without a window.
	SourceCategory syphon{"syphon", T("Syphon (Mac)"), T("ProPresenter, Resolume, Millumin… envoient leur image directement")};
	syphon.sourceId = firstAvailable({"syphon-input"});
	syphon.deviceKey = "uuid";
	if (!syphon.sourceId.isEmpty())
		list << syphon;

	SourceCategory slides{"slides", T("Diaporama ou présentation"), T("Un dossier de photos, ou une présentation exportée en images")};
	slides.kind = SourceCategory::File;
	slides.sourceId = firstAvailable({"slideshow_v2", "slideshow"});
	slides.missing = T("Le module diaporama manque.");
	list << slides;

	SourceCategory web{"web", T("Page web"), T("Site, tableau de scores, chat du direct, alertes")};
	web.kind = SourceCategory::Link;
	web.sourceId = firstAvailable({"browser_source"});
	web.missing = T("Le module navigateur n'est pas encore dans cette version. En attendant, ouvrez la page dans "
			"votre navigateur et ajoutez-la avec « Fenêtre d'un logiciel ».");
	list << web;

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

SourceCategory computerSoundCategory()
{
	SourceCategory c{"computer", T("Son de l'ordinateur"), T("Vidéos, musique, appel en cours sur cet ordinateur")};
	// Mac: ScreenCaptureKit audio (macOS 13 and later); Windows: WASAPI loopback.
	c.sourceId = firstAvailable({"sck_audio_capture", "wasapi_output_capture", "pulse_output_capture"});
	c.missing = T("La capture du son de l'ordinateur n'est pas disponible sur cette machine.");
	if (c.sourceId.isEmpty())
		c.kind = SourceCategory::Unavailable;
	return c;
}

SourceCategory appSoundCategory()
{
	SourceCategory c{"appsound", T("Son d'un seul logiciel"), T("Seulement Spotify, Zoom, le navigateur… pas les bips de l'ordinateur")};
	c.sourceId = firstAvailable({"sck_audio_capture", "wasapi_process_output_capture"});
	c.deviceKey = c.sourceId == "sck_audio_capture" ? "application" : "window";
	c.missing = T("Le son d'un seul logiciel n'est pas disponible sur cette machine (Mac : macOS 13 ou plus ; "
		      "Windows 10 2004 ou plus).");
	if (c.sourceId.isEmpty())
		c.kind = SourceCategory::Unavailable;
	return c;
}

obs_data_t *computerSoundSettings(const SourceCategory &c)
{
	obs_data_t *d = obs_data_create();
	if (c.sourceId == "sck_audio_capture")
		obs_data_set_int(d, "type", 0); // whole computer, not one application
	else
		obs_data_set_string(d, "device_id", "default");
	return d;
}

QVector<SourceDevice> devices(const SourceCategory &c)
{
	QVector<SourceDevice> out;
	if ((c.kind != SourceCategory::Devices && c.key != "appsound") || c.sourceId.isEmpty())
		return out;
#ifdef __linux__
	// The Linux V4L2 module crashes when asked for devices on a machine with none.
	if (c.sourceId == "v4l2_input" && QDir("/dev").entryList({"video*"}, QDir::System).isEmpty())
		return out;
#endif
	// Some inputs (Linux V4L2, others) only list devices for a real instance,
	// so a short-lived private source is created just to read its properties.
	obs_data_t *probeSettings = nullptr;
	if (c.key == "window" && c.sourceId == "screen_capture") {
		probeSettings = obs_data_create();
		obs_data_set_int(probeSettings, "type", 1); // one window
	} else if (c.key == "app" || (c.key == "appsound" && c.sourceId == "sck_audio_capture")) {
		probeSettings = obs_data_create();
		obs_data_set_int(probeSettings, "type", c.key == "app" ? 2 : 1); // one application
	} else if (c.key == "game") {
		probeSettings = obs_data_create();
		obs_data_set_string(probeSettings, "capture_mode", "window");
	}
	obs_source_t *probe = obs_source_create_private(c.sourceId.toUtf8().constData(), "probe", probeSettings);
	obs_data_release(probeSettings);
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
	// Mac: an iPhone (Continuity Camera) or a camera of a type the module skips.
	if (c.key == "camera" && c.deviceKey == "device")
		for (const platform::CameraDevice &e : platform::extraCameras()) {
			bool known = false;
			for (const SourceDevice &d : out)
				known = known || d.value == e.id;
			if (!known && !e.id.isEmpty())
				out << SourceDevice{e.name, e.id};
		}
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
	} else if (c.key == "obs") {
		// value = "rtmp:1936" or "srt:9101": the régie listens, OBS / vMix sends.
		const QString proto = value.section(':', 0, 0), port = value.section(':', 1, 1);
		obs_data_set_bool(d, "is_local_file", false);
		if (proto == "srt") {
			const QString url = QString("srt://0.0.0.0:%1?mode=listener&latency=200000").arg(port);
			obs_data_set_string(d, "input", url.toUtf8().constData());
			obs_data_set_string(d, "input_format", "mpegts");
		} else {
			obs_data_set_string(d, "input", QString("rtmp://0.0.0.0:%1/live/studiospace").arg(port).toUtf8().constData());
			obs_data_set_string(d, "input_format", "flv");
			obs_data_set_string(d, "ffmpeg_options", "listen=1");
		}
		obs_data_set_bool(d, "hw_decode", kHwDecode);
		obs_data_set_bool(d, "clear_on_media_end", false);
		obs_data_set_int(d, "reconnect_delay_sec", 1);
	} else if (c.key == "software") {
		// The régie listens like a small RTMP server; the key is the last part.
		obs_data_set_bool(d, "is_local_file", false);
		obs_data_set_string(d, "input", QString("rtmp://0.0.0.0:%1/live/studiospace").arg(value).toUtf8().constData());
		obs_data_set_string(d, "input_format", "flv");
		obs_data_set_string(d, "ffmpeg_options", "listen=1");
		obs_data_set_bool(d, "hw_decode", kHwDecode);
		obs_data_set_bool(d, "clear_on_media_end", false);
		obs_data_set_int(d, "reconnect_delay_sec", 1);
	} else if (c.key == "link" || c.key == "ipcam") {
		obs_data_set_bool(d, "is_local_file", false);
		obs_data_set_string(d, "input", value.toUtf8().constData());
		const bool file = !value.startsWith("rtsp") && !value.startsWith("rtmp") && !value.startsWith("srt") &&
				  !value.contains(".m3u8");
		obs_data_set_bool(d, "looping", file);
		if (value.startsWith("rtsp"))
			obs_data_set_string(d, "ffmpeg_options", "rtsp_transport=tcp"); // no grey pictures over Wi-Fi
		obs_data_set_bool(d, "hw_decode", kHwDecode);
		obs_data_set_bool(d, "clear_on_media_end", false);
		obs_data_set_int(d, "reconnect_delay_sec", 2);
	} else if (c.key == "web") {
		obs_data_set_string(d, "url", value.toUtf8().constData());
		obs_data_set_int(d, "width", 1920);
		obs_data_set_int(d, "height", 1080);
		obs_data_set_bool(d, "reroute_audio", true);
	} else if (c.key == "slides") {
		obs_data_array_t *files = obs_data_array_create();
		for (const QString &f : imagesIn(value)) {
			obs_data_t *it = obs_data_create();
			obs_data_set_string(it, "value", f.toUtf8().constData());
			obs_data_array_push_back(files, it);
			obs_data_release(it);
		}
		obs_data_set_array(d, "files", files);
		obs_data_array_release(files);
		obs_data_set_int(d, "slide_time", 6000);
		obs_data_set_string(d, "transition", "fade");
		obs_data_set_int(d, "transition_speed", 700);
		obs_data_set_bool(d, "loop", true);
		obs_data_set_string(d, "playback_behavior", "always_play");
	} else if (c.key == "window") {
		if (c.sourceId == "screen_capture") {
			obs_data_set_int(d, "type", 1);
			obs_data_set_int(d, "window", value.toLongLong());
			obs_data_set_bool(d, "show_cursor", false);
		} else {
			obs_data_set_string(d, c.deviceKey.toUtf8().constData(), value.toUtf8().constData());
			if (c.sourceId == "window_capture")
				obs_data_set_int(d, "method", 0); // automatic
		}
	} else if (c.key == "app") {
		obs_data_set_int(d, "type", 2);
		obs_data_set_string(d, "application", value.toUtf8().constData());
		obs_data_set_bool(d, "show_cursor", false);
	} else if (c.key == "game") {
		if (value.isEmpty()) {
			obs_data_set_string(d, "capture_mode", "any_fullscreen");
		} else {
			obs_data_set_string(d, "capture_mode", "window");
			obs_data_set_string(d, "window", value.toUtf8().constData());
		}
		obs_data_set_bool(d, "capture_cursor", false);
	} else if (c.key == "syphon") {
		obs_data_set_string(d, "uuid", value.toUtf8().constData());
	} else if (c.key == "appsound") {
		if (c.sourceId == "sck_audio_capture") {
			obs_data_set_int(d, "type", 1);
			obs_data_set_string(d, "application", value.toUtf8().constData());
		} else {
			obs_data_set_string(d, "window", value.toUtf8().constData());
			obs_data_set_int(d, "priority", 2); // same program, any window
		}
	} else if (c.key == "decklink") {
		obs_data_set_string(d, "device_hash", value.toUtf8().constData());
		obs_data_set_int(d, "mode_id", -1); // detects the camera's format by itself
		obs_data_set_bool(d, "buffering", false);
		obs_data_set_bool(d, "deactivate_when_not_showing", false);
	} else if (c.key == "phone" || c.key == "guest" || c.key == "micphone") {
		obs_data_set_string(d, "room", value.toUtf8().constData());
		obs_data_set_string(d, "mode", c.key == "phone" ? "camera" : c.key == "micphone" ? "micro" : "guest");
	} else if (!c.deviceKey.isEmpty()) {
		bool isInt = false;
		const long long n = value.toLongLong(&isInt);
		if (isInt && (c.deviceKey == "monitor_id" || c.deviceKey == "screen" || c.deviceKey == "display"))
			obs_data_set_int(d, c.deviceKey.toUtf8().constData(), n);
		else
			obs_data_set_string(d, c.deviceKey.toUtf8().constData(), value.toUtf8().constData());
		if (c.sourceId == "dshow_input")
			obs_data_set_bool(d, "active", true);
		// macOS: the régie's own windows are left out of a screen capture,
		// otherwise showing that screen films the régie filming itself
		// (endless tunnel, and the engine draws it again and again).
		if (c.key == "screen" && c.sourceId == "screen_capture")
			obs_data_set_bool(d, "hide_obs", true);
	}
	return d;
}

QStringList imagesIn(const QString &folder)
{
	QStringList out;
	const QDir dir(folder);
	for (const QString &f : dir.entryList({"*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp", "*.gif", "*.PNG", "*.JPG", "*.JPEG"},
					      QDir::Files, QDir::Name | QDir::IgnoreCase))
		out << dir.absoluteFilePath(f);
	return out;
}

QString localUrl(const QString &scheme, int port, const QString &path)
{
	const QString srt = phoneUrl(port);
	return scheme + srt.mid(3) + path;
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
