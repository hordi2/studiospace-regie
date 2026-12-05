#include "engine.h"
#include "platform.h"
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <cmath>

// Charter colours used for the simulated cameras (ABGR as libobs expects).
static const uint32_t kColors[] = {0xFFFF5B1A, 0xFF460D0D, 0xFF573DFF, 0xFF5EC522,
				   0xFFFFA67E, 0xFF240B07, 0xFF46180D, 0xFFFFFFFF};

static void addModulePaths()
{
	// Packaged app: obs-plugins and data ship next to the executable.
	const QString app = QCoreApplication::applicationDirPath();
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
	if (!obs_startup("fr-FR", nullptr, nullptr)) {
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
	ovi.output_format = VIDEO_FORMAT_NV12;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.adapter = 0;
	ovi.gpu_conversion = true;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	int r = obs_reset_video(&ovi);
	if (r != OBS_VIDEO_SUCCESS) {
		*error = QString("Réglage vidéo refusé (code %1).").arg(r);
		return false;
	}

	obs_audio_info oai = {48000, SPEAKERS_STEREO};
	if (!obs_reset_audio(&oai)) {
		*error = "Réglage audio refusé.";
		return false;
	}

	obs_find_modules2(&loadModule, nullptr);
	obs_post_load_modules();

	m_scene = obs_scene_create("Programme");
	obs_set_output_source(0, obs_scene_get_source(m_scene));
	setSourceCount(s.sources);
	return true;
}

void Engine::stop()
{
	if (!m_started)
		return;
	obs_set_output_source(0, nullptr);
	for (auto *it : m_items)
		obs_sceneitem_remove(it);
	m_items.clear();
	obs_scene_release(m_scene);
	m_scene = nullptr;
	obs_shutdown();
	m_started = false;
}

obs_source_t *Engine::makeSource(int i)
{
	const QByteArray name = QString("Caméra %1").arg(i + 1).toUtf8();
	obs_data_t *d = obs_data_create();
	obs_source_t *src;
	if (!m_settings.media.isEmpty()) {
		obs_data_set_string(d, "local_file", m_settings.media.toUtf8().constData());
		obs_data_set_bool(d, "looping", true);
		obs_data_set_bool(d, "hw_decode", true);
		src = obs_source_create("ffmpeg_source", name.constData(), d, nullptr);
	} else {
		obs_data_set_int(d, "color", kColors[i % 8]);
		obs_data_set_int(d, "width", m_settings.width);
		obs_data_set_int(d, "height", m_settings.height);
		src = obs_source_create("color_source_v3", name.constData(), d, nullptr);
	}
	obs_data_release(d);
	return src;
}

void Engine::setSourceCount(int n)
{
	n = std::clamp(n, 0, 32);
	while (int(m_items.size()) > n) {
		obs_sceneitem_remove(m_items.back());
		m_items.pop_back();
	}
	while (int(m_items.size()) < n) {
		obs_source_t *src = makeSource(int(m_items.size()));
		if (!src)
			break;
		m_items.push_back(obs_scene_add(m_scene, src));
		obs_source_release(src);
	}
	layout();
}

// Multiview-style grid so every simulated camera is composited each frame.
void Engine::layout()
{
	const int n = int(m_items.size());
	if (!n)
		return;
	const int cols = int(std::ceil(std::sqrt(double(n))));
	const int rows = (n + cols - 1) / cols;
	const float cw = float(m_settings.width) / cols, ch = float(m_settings.height) / rows;
	for (int i = 0; i < n; ++i) {
		vec2 pos = {cw * (i % cols), ch * (i / cols)};
		vec2 bounds = {cw, ch};
		obs_sceneitem_set_pos(m_items[i], &pos);
		obs_sceneitem_set_bounds_type(m_items[i], OBS_BOUNDS_SCALE_INNER);
		obs_sceneitem_set_bounds(m_items[i], &bounds);
	}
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

bool Engine::snapshot(const QString &path)
{
	const uint32_t w = m_settings.width, h = m_settings.height;
	QImage img(int(w), int(h), QImage::Format_RGBA8888);
	bool ok = false;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
	if (gs_texrender_begin(tr, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
		obs_render_main_texture();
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
	return ok && img.save(path);
}
