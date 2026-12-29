#include "engine.h"
#include <cstring>
#include "transitions.h"
#include "gradefilter.h"
#include "framesource.h"
#include "elementsource.h"
#include "overlaysource.h"
#include "vertical.h"
#include "deskinput.h"
#include "ndi.h"
#include "guests.h"
#include "platform.h"
#include "appsettings.h"
#include <QCoreApplication>
#include <QDir>
#include <QImage>

static void addPath(const QString &bin, const QString &data)
{
	obs_add_module_path(bin.toUtf8().constData(), data.toUtf8().constData());
}

static void addModulePaths()
{
	const QString app = QCoreApplication::applicationDirPath();
#ifdef __APPLE__
	// StudioSpace.app: same layout as OBS.app, one bundle per plugin in
	// Contents/PlugIns, libobs.framework and its data in Contents/Frameworks.
	const QString plugins = QDir::cleanPath(app + "/../PlugIns");
	if (QDir(plugins).exists())
		addPath(plugins + "/%module%.plugin/Contents/MacOS", plugins + "/%module%.plugin/Contents/Resources");
#else
	// Windows package: one folder per plugin (OBS 33 layout), libobs data in data/libobs.
	if (QDir(app + "/core").exists())
		addPath(app + "/core/%module%", app + "/core/%module%/data");
	if (QDir(app + "/plugins").exists())
		addPath(app + "/plugins/%module%", app + "/plugins/%module%/data");
	if (QDir(app + "/obs-plugins/64bit").exists())
		addPath(app + "/obs-plugins/64bit", app + "/data/obs-plugins/%module%");
	if (QDir(app + "/data/libobs").exists())
		obs_add_data_path((app + "/data/libobs/").toUtf8().constData());
#endif
	// Older packaged layout: obs-plugins and data next to the executable.
	const QString bin = app + "/obs-plugins";
	if (QDir(bin).exists()) {
		obs_add_data_path((app + "/data/libobs/").toUtf8().constData());
		obs_add_module_path(bin.toUtf8().constData(),
				    (app + "/data/obs-plugins/%module%").toUtf8().constData());
	}
	// Developer override, e.g. an obs-studio install prefix.
	const QByteArray env = qgetenv("STUDIOSPACE_OBS_PREFIX");
	if (!env.isEmpty()) {
		const QString p = QString::fromUtf8(env);
		obs_add_data_path((p + "/share/obs/libobs/").toUtf8().constData());
		obs_add_module_path((p + "/lib/obs-plugins").toUtf8().constData(),
				    (p + "/share/obs/obs-plugins/%module%").toUtf8().constData());
	}
}

// Modules written for the OBS Studio interface: they expect its main window and
// crash without it, so StudioSpace never loads them.
static bool isFrontendModule(const QString &name)
{
	static const char *blocked[] = {"frontend-tools", "obs-websocket", "decklink-output-ui",
					"decklink-captions", "obs-scripting", "aja-output-ui"};
	for (const char *b : blocked)
		if (name == b)
			return true;
	return false;
}

static void loadModule(void *, const obs_module_info2 *info)
{
	if (isFrontendModule(QString::fromUtf8(info->name)))
		return;
	obs_module_t *module = nullptr;
	if (obs_open_module(&module, info->bin_path, info->data_path) == MODULE_SUCCESS)
		obs_init_module(module);
}

bool Engine::start(const EngineSettings &s, QString *error)
{
	m_settings = s;
	platform::prepareObs();
	// Plugins keep their own files (e.g. the list of streaming services) in the
	// app's folder, never in the current directory.
	const QString modulesDir = appsettings::folder() + "/modules";
	QDir().mkpath(modulesDir);
	const QByteArray pluginConfig = modulesDir.toUtf8();
	if (!obs_startup("fr-FR", pluginConfig.constData(), nullptr)) {
		*error = "Le moteur libobs n'a pas démarré.";
		return false;
	}
	m_started = true;
	addModulePaths();

	obs_video_info ovi = {};
	ovi.graphics_module = platform::graphicsModule();
	ovi.fps_num = s.fps;
	ovi.fps_den = 1;
	ovi.base_width = ovi.output_width = s.width;
	ovi.base_height = ovi.output_height = s.height;
	ovi.output_format = s.hdr.isEmpty() ? VIDEO_FORMAT_NV12 : VIDEO_FORMAT_P010;
	ovi.colorspace = s.hdr == "pq" ? VIDEO_CS_2100_PQ : s.hdr == "hlg" ? VIDEO_CS_2100_HLG : VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.adapter = 0;
	ovi.gpu_conversion = true;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	int r = obs_reset_video(&ovi);
	if (r != OBS_VIDEO_SUCCESS && !s.hdr.isEmpty()) {
		// The graphics card refuses HDR: back to SDR rather than no picture.
		ovi.output_format = VIDEO_FORMAT_NV12;
		ovi.colorspace = VIDEO_CS_709;
		r = obs_reset_video(&ovi);
	}
	if (!s.hdr.isEmpty())
		obs_set_video_levels(300.0f, 1000.0f); // SDR white 300 nits, HDR peak 1000 nits
	if (r != OBS_VIDEO_SUCCESS) {
		*error = QString("Réglage vidéo refusé (code %1).").arg(r);
		return false;
	}

	// Sound waits for the latest source before it is mixed, and the picture
	// waits for the sound. libobs lets that wait grow to about a second (remote
	// guests, phones, network cameras); with "Retard le plus court" it stops at
	// 300 ms, which keeps a margin against crackles.
	obs_audio_info2 oai = {};
	oai.samples_per_sec = 48000;
	oai.speakers = SPEAKERS_STEREO;
	if (appsettings::get("diffusion/delai_court", true).toBool())
		oai.max_buffering_ms = 300;
	if (!obs_reset_audio2(&oai)) {
		*error = "Réglage audio refusé.";
		return false;
	}

	obs_find_modules2(&loadModule, nullptr);
	obs_post_load_modules();
	if (ovi.colorspace != VIDEO_CS_709) {
		// HDR needs a 10-bit HEVC hardware encoder; without one, back to SDR.
		bool hevc = false;
		const char *id = nullptr;
		for (size_t i = 0; !hevc && obs_enum_encoder_types(i, &id); ++i)
			for (const char *h : {"com.apple.videotoolbox.videoencoder.ave.hevc", "obs_nvenc_hevc_tex",
					      "h265_texture_amf", "obs_qsv11_hevc"})
				hevc = hevc || strcmp(id, h) == 0;
		if (!hevc) {
			blog(LOG_WARNING, "StudioSpace: no HEVC encoder, HDR turned off");
			ovi.output_format = VIDEO_FORMAT_NV12;
			ovi.colorspace = VIDEO_CS_709;
			obs_reset_video(&ovi);
			m_settings.hdr.clear();
		}
	}
	transitions::registerAll();
	grade::registerFilter();
	frame::registerSource();
	element::registerSource();
	overlay_source::registerSource();
	Vertical::registerSource();
	desk::registerSource();
	guests::registerSources();
	ndi::load();
	ndi::registerSource();

	return true;
}

void Engine::stop()
{
	if (!m_started)
		return;
	for (uint32_t ch = 0; ch < MAX_CHANNELS; ++ch)
		obs_set_output_source(ch, nullptr);
	desk::shutdown();
	ndi::shutdown();
	obs_shutdown();
	m_started = false;
}

EngineStats Engine::stats() const
{
	EngineStats st;
	if (!m_started)
		return st;
	st.activeFps = obs_get_active_fps();
	st.frameTimeMs = obs_get_average_frame_time_ns() / 1e6;
	st.renderedFrames = obs_get_total_frames();
	st.laggedFrames = obs_get_lagged_frames();
	if (video_t *v = obs_get_video()) {
		st.encodeTotal = video_output_get_total_frames(v);
		st.encodeSkipped = video_output_get_skipped_frames(v);
	}
	return st;
}

QString Engine::graphicsName() const
{
	obs_enter_graphics();
	QString n = QString::fromUtf8(gs_get_device_name());
	obs_leave_graphics();
	return n;
}

QImage Engine::grabProgram(bool clean, uint32_t outW, uint32_t outH)
{
	// The picture is drawn at the programme size, then read back at outW × outH (smaller = quicker).
	const uint32_t fw = m_settings.width, fh = m_settings.height;
	const uint32_t w = outW && outH ? outW : fw, h = outW && outH ? outH : fh;
	QImage img(int(w), int(h), QImage::Format_RGBA8888);
	bool ok = false;
	obs_source_t *program = clean ? obs_get_output_source(0) : nullptr;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
	if (gs_texrender_begin(tr, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(fw), 0.0f, float(fh), -100.0f, 100.0f);
		if (clean) {
			if (program)
				obs_source_video_render(program);
		} else {
			obs_render_main_texture();
		}
		gs_texrender_end(tr);
		gs_stage_texture(stage, gs_texrender_get_texture(tr));
		uint8_t *data;
		uint32_t linesize;
		if (gs_stagesurface_map(stage, &data, &linesize)) {
			for (uint32_t y = 0; y < h; ++y)
				memcpy(img.scanLine(int(y)), data + y * linesize, w * 4);
			gs_stagesurface_unmap(stage);
			ok = true;
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	obs_source_release(program);
	return ok ? img : QImage();
}

QImage Engine::grabSource(obs_source_t *source, uint32_t w, uint32_t h, bool fit)
{
	if (!source || !w || !h)
		return {};
	// fit: the whole source shrunk into w × h (otherwise drawn at its own size from the top left).
	const uint32_t sw = fit && obs_source_get_width(source) ? obs_source_get_width(source) : w;
	const uint32_t sh = fit && obs_source_get_height(source) ? obs_source_get_height(source) : h;
	QImage img(int(w), int(h), QImage::Format_RGBA8888);
	bool ok = false;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
	if (gs_texrender_begin(tr, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(sw), 0.0f, float(sh), -100.0f, 100.0f);
		obs_source_video_render(source);
		gs_texrender_end(tr);
		gs_stage_texture(stage, gs_texrender_get_texture(tr));
		uint8_t *data;
		uint32_t linesize;
		if (gs_stagesurface_map(stage, &data, &linesize)) {
			for (uint32_t y = 0; y < h; ++y)
				memcpy(img.scanLine(int(y)), data + y * linesize, w * 4);
			gs_stagesurface_unmap(stage);
			ok = true;
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return ok ? img : QImage();
}

bool Engine::snapshot(const QString &path)
{
	const QImage img = grabProgram(false);
	return !img.isNull() && img.save(path);
}
