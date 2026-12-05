#include "ndi.h"
#include "ui/i18n.h"
#include <Processing.NDI.Lib.h>
#include <util/platform.h>
#include <QDir>
#include <QLibrary>
#include <QProcessEnvironment>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>

namespace {

const NDIlib_v6 *g_ndi = nullptr;
QLibrary *g_lib = nullptr;
NDIlib_find_instance_t g_finder = nullptr;
std::mutex g_findLock;

struct Receiver;
std::mutex g_recvLock;
std::map<QString, Receiver *> g_receivers; // by NDI name, for PTZ

QStringList candidates()
{
	QStringList out;
	const QString redist = qEnvironmentVariable(NDILIB_REDIST_FOLDER);
	if (!redist.isEmpty())
		out << QDir(redist).filePath(NDILIB_LIBRARY_NAME);
#if defined(_WIN32)
	out << "C:/Program Files/NDI/NDI 6 Runtime/v6/" NDILIB_LIBRARY_NAME
	    << "C:/Program Files/NDI/NDI 6 Tools/Runtime/" NDILIB_LIBRARY_NAME;
#elif defined(__APPLE__)
	out << "/usr/local/lib/libndi.dylib" << "/Library/NDI SDK for Apple/lib/macOS/libndi.dylib"
	    << "/Applications/NDI Video Monitor.app/Contents/Frameworks/libndi_advanced.dylib";
#else
	out << "/usr/lib/libndi.so.6" << "/usr/local/lib/libndi.so.6" << "libndi.so.6" << "libndi.so.5";
#endif
	return out;
}

// One NDI receiver per source, on its own thread.
struct Receiver {
	obs_source_t *source = nullptr;
	QString name;
	bool lowBandwidth = false;
	NDIlib_recv_instance_t recv = nullptr;
	std::mutex lock; // guards recv for PTZ calls from the UI
	std::thread thread;
	std::atomic<bool> running{false};

	void start()
	{
		stop();
		if (!g_ndi || name.isEmpty())
			return;
		running = true;
		thread = std::thread([this] { run(); });
		std::lock_guard<std::mutex> g(g_recvLock);
		g_receivers[name] = this;
	}

	void stop()
	{
		{
			std::lock_guard<std::mutex> g(g_recvLock);
			auto it = g_receivers.find(name);
			if (it != g_receivers.end() && it->second == this)
				g_receivers.erase(it);
		}
		running = false;
		if (thread.joinable())
			thread.join();
	}

	void run()
	{
		const QByteArray n = name.toUtf8();
		NDIlib_source_t src;
		src.p_ndi_name = n.constData();
		NDIlib_recv_create_v3_t cfg;
		cfg.source_to_connect_to = src;
		cfg.color_format = NDIlib_recv_color_format_UYVY_BGRA;
		cfg.bandwidth = lowBandwidth ? NDIlib_recv_bandwidth_lowest : NDIlib_recv_bandwidth_highest;
		cfg.allow_video_fields = false;
		cfg.p_ndi_recv_name = "StudioSpace";
		NDIlib_recv_instance_t r = g_ndi->recv_create_v3(&cfg);
		if (!r)
			return;
		{
			std::lock_guard<std::mutex> g(lock);
			recv = r;
		}
		while (running) {
			NDIlib_video_frame_v2_t video;
			NDIlib_audio_frame_v3_t audio;
			switch (g_ndi->recv_capture_v3(r, &video, &audio, nullptr, 100)) {
			case NDIlib_frame_type_video:
				outputVideo(video);
				g_ndi->recv_free_video_v2(r, &video);
				break;
			case NDIlib_frame_type_audio:
				outputAudio(audio);
				g_ndi->recv_free_audio_v3(r, &audio);
				break;
			default:
				break;
			}
		}
		{
			std::lock_guard<std::mutex> g(lock);
			recv = nullptr;
		}
		g_ndi->recv_destroy(r);
		obs_source_output_video(source, nullptr);
	}

	void outputVideo(const NDIlib_video_frame_v2_t &v)
	{
		obs_source_frame f = {};
		switch (v.FourCC) {
		case NDIlib_FourCC_video_type_UYVY:
		case NDIlib_FourCC_video_type_UYVA: // alpha plane ignored
			f.format = VIDEO_FORMAT_UYVY;
			break;
		case NDIlib_FourCC_video_type_BGRA:
			f.format = VIDEO_FORMAT_BGRA;
			break;
		case NDIlib_FourCC_video_type_BGRX:
			f.format = VIDEO_FORMAT_BGRX;
			break;
		case NDIlib_FourCC_video_type_RGBA:
		case NDIlib_FourCC_video_type_RGBX:
			f.format = VIDEO_FORMAT_RGBA;
			break;
		default:
			return;
		}
		f.data[0] = v.p_data;
		f.linesize[0] = uint32_t(v.line_stride_in_bytes);
		f.width = uint32_t(v.xres);
		f.height = uint32_t(v.yres);
		f.timestamp = os_gettime_ns();
		f.full_range = false;
		video_format_get_parameters_for_format(VIDEO_CS_709, VIDEO_RANGE_PARTIAL, f.format, f.color_matrix,
						       f.color_range_min, f.color_range_max);
		obs_source_output_video(source, &f);
	}

	void outputAudio(const NDIlib_audio_frame_v3_t &a)
	{
		if (a.FourCC != NDIlib_FourCC_audio_type_FLTP || a.no_channels < 1)
			return;
		obs_source_audio o = {};
		const int ch = std::min(a.no_channels, 2);
		for (int c = 0; c < ch; ++c)
			o.data[c] = a.p_data + size_t(c) * size_t(a.channel_stride_in_bytes);
		o.frames = uint32_t(a.no_samples);
		o.speakers = ch == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
		o.format = AUDIO_FORMAT_FLOAT_PLANAR;
		o.samples_per_sec = uint32_t(a.sample_rate);
		o.timestamp = os_gettime_ns();
		obs_source_output_audio(source, &o);
	}
};

template <typename F> void withRecv(const QString &name, F fn)
{
	if (!g_ndi)
		return;
	std::lock_guard<std::mutex> g(g_recvLock);
	auto it = g_receivers.find(name);
	if (it == g_receivers.end())
		return;
	std::lock_guard<std::mutex> g2(it->second->lock);
	if (it->second->recv)
		fn(it->second->recv);
}

const char *ndiName(void *) { return "Caméra NDI"; }

void ndiUpdate(void *data, obs_data_t *s)
{
	auto *r = static_cast<Receiver *>(data);
	const QString name = QString::fromUtf8(obs_data_get_string(s, "ndi_source_name"));
	const bool low = obs_data_get_bool(s, "low_bandwidth");
	if (name == r->name && low == r->lowBandwidth && r->running)
		return;
	r->stop();
	r->name = name;
	r->lowBandwidth = low;
	r->start();
}

void *ndiCreate(obs_data_t *s, obs_source_t *source)
{
	auto *r = new Receiver;
	r->source = source;
	ndiUpdate(r, s);
	return r;
}

void ndiDestroy(void *data)
{
	auto *r = static_cast<Receiver *>(data);
	r->stop();
	delete r;
}

obs_properties_t *ndiProperties(void *)
{
	obs_properties_t *p = obs_properties_create();
	obs_property_t *list = obs_properties_add_list(p, "ndi_source_name", "Source NDI", OBS_COMBO_TYPE_LIST,
						       OBS_COMBO_FORMAT_STRING);
	for (const QString &n : ndi::sources())
		obs_property_list_add_string(list, n.toUtf8().constData(), n.toUtf8().constData());
	obs_properties_add_bool(p, "low_bandwidth", "Basse définition (réseau faible)");
	return p;
}

} // namespace

namespace ndi {

bool load()
{
	if (g_ndi)
		return true;
	for (const QString &path : candidates()) {
		auto *lib = new QLibrary(path);
		if (!lib->load()) {
			delete lib;
			continue;
		}
		using LoadFn = const NDIlib_v6 *(*)();
		auto fn = reinterpret_cast<LoadFn>(lib->resolve("NDIlib_v6_load"));
		if (!fn)
			fn = reinterpret_cast<LoadFn>(lib->resolve("NDIlib_v5_load"));
		const NDIlib_v6 *api = fn ? fn() : nullptr;
		if (api && api->initialize()) {
			g_ndi = api;
			g_lib = lib;
			blog(LOG_INFO, "[StudioSpace] NDI runtime loaded: %s", path.toUtf8().constData());
			return true;
		}
		lib->unload();
		delete lib;
	}
	blog(LOG_INFO, "[StudioSpace] NDI runtime not installed");
	return false;
}

bool available() { return g_ndi != nullptr; }

QString missingText()
{
	return T("Installez « NDI Tools » (gratuit, ndi.video/tools), puis relancez StudioSpace.");
}

void registerSource()
{
	static obs_source_info info = {};
	info.id = "studiospace_ndi";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = ndiName;
	info.create = ndiCreate;
	info.destroy = ndiDestroy;
	info.update = ndiUpdate;
	info.get_properties = ndiProperties;
	obs_register_source(&info);
}

QStringList sources()
{
	QStringList out;
	if (!g_ndi)
		return out;
	std::lock_guard<std::mutex> g(g_findLock);
	if (!g_finder) {
		NDIlib_find_create_t cfg;
		cfg.show_local_sources = true;
		g_finder = g_ndi->find_create_v2(&cfg);
		if (!g_finder)
			return out;
		g_ndi->find_wait_for_sources(g_finder, 1500); // first look: give cameras time to answer
	}
	uint32_t n = 0;
	const NDIlib_source_t *list = g_ndi->find_get_current_sources(g_finder, &n);
	for (uint32_t i = 0; i < n; ++i)
		out << QString::fromUtf8(list[i].p_ndi_name);
	return out;
}

void shutdown()
{
	if (!g_ndi)
		return;
	{
		std::lock_guard<std::mutex> g(g_findLock);
		if (g_finder)
			g_ndi->find_destroy(g_finder);
		g_finder = nullptr;
	}
	g_ndi->destroy();
	g_ndi = nullptr;
	// The library stays loaded until the process ends (receivers may still unwind).
}

bool ptzSupported(const QString &name)
{
	bool ok = false;
	withRecv(name, [&](NDIlib_recv_instance_t r) { ok = g_ndi->recv_ptz_is_supported(r); });
	return ok;
}

void ptzMove(const QString &name, float pan, float tilt)
{
	// NDI: positive pan = left, positive tilt = up.
	withRecv(name, [&](NDIlib_recv_instance_t r) { g_ndi->recv_ptz_pan_tilt_speed(r, -pan, tilt); });
}

void ptzZoom(const QString &name, float speed)
{
	withRecv(name, [&](NDIlib_recv_instance_t r) { g_ndi->recv_ptz_zoom_speed(r, speed); });
}

void ptzPreset(const QString &name, int n, bool store)
{
	withRecv(name, [&](NDIlib_recv_instance_t r) {
		if (store)
			g_ndi->recv_ptz_store_preset(r, n);
		else
			g_ndi->recv_ptz_recall_preset(r, n, 1.0f);
	});
}

void ptzAutoFocus(const QString &name)
{
	withRecv(name, [&](NDIlib_recv_instance_t r) { g_ndi->recv_ptz_auto_focus(r); });
}

} // namespace ndi
