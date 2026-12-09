#include "deskinput.h"
#include "ui/i18n.h"
#include "miniaudio.h"
#include <util/platform.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

constexpr uint32_t kRate = 48000;
std::atomic<bool> g_test{false};

struct Input {
	obs_source_t *source;
	int channel;
	bool stereo;
	std::vector<float> buffer;
};

// One opened device, shared by all its inputs.
struct Capture {
	QString name;
	uint32_t channels = 0;
	bool test = false;
	ma_device device{};
	bool opened = false;
	std::thread testThread;
	std::atomic<bool> running{false};
	std::mutex lock;
	std::vector<Input *> inputs;

	void deliver(const float *frames, uint32_t count)
	{
		const uint64_t ts = os_gettime_ns() - uint64_t(count) * 1000000000ull / kRate;
		std::lock_guard<std::mutex> g(lock);
		for (Input *in : inputs) {
			if (in->channel >= int(channels))
				continue;
			const bool pair = in->stereo && in->channel + 1 < int(channels);
			const int width = pair ? 2 : 1;
			in->buffer.resize(size_t(count) * width);
			for (uint32_t f = 0; f < count; ++f)
				for (int c = 0; c < width; ++c)
					in->buffer[size_t(f) * width + c] = frames[size_t(f) * channels + in->channel + c];
			obs_source_audio a = {};
			a.data[0] = reinterpret_cast<const uint8_t *>(in->buffer.data());
			a.frames = count;
			a.speakers = pair ? SPEAKERS_STEREO : SPEAKERS_MONO;
			a.format = AUDIO_FORMAT_FLOAT;
			a.samples_per_sec = kRate;
			a.timestamp = ts;
			obs_source_output_audio(in->source, &a);
		}
	}
};

std::mutex g_lock;
std::map<QString, std::shared_ptr<Capture>> g_captures;
std::unique_ptr<ma_context> g_context;

ma_context *context()
{
	if (!g_context) {
		g_context = std::make_unique<ma_context>();
		if (ma_context_init(nullptr, 0, nullptr, g_context.get()) != MA_SUCCESS)
			g_context.reset();
	}
	return g_context.get();
}

void onFrames(ma_device *dev, void *, const void *input, ma_uint32 count)
{
	auto *cap = static_cast<Capture *>(dev->pUserData);
	if (input)
		cap->deliver(static_cast<const float *>(input), count);
}

bool findDevice(const QString &name, ma_device_id *id, uint32_t *channels)
{
	ma_context *ctx = context();
	if (!ctx)
		return false;
	ma_device_info *infos = nullptr;
	ma_uint32 count = 0;
	if (ma_context_get_devices(ctx, nullptr, nullptr, &infos, &count) != MA_SUCCESS)
		return false;
	for (ma_uint32 i = 0; i < count; ++i) {
		if (QString::fromUtf8(infos[i].name) != name)
			continue;
		ma_device_info full{};
		uint32_t best = 2;
		if (ma_context_get_device_info(ctx, ma_device_type_capture, &infos[i].id, &full) == MA_SUCCESS)
			for (ma_uint32 f = 0; f < full.nativeDataFormatCount; ++f)
				best = std::max(best, uint32_t(full.nativeDataFormats[f].channels));
		*id = infos[i].id;
		*channels = std::min<uint32_t>(best, MA_MAX_CHANNELS);
		return true;
	}
	return false;
}

std::shared_ptr<Capture> open(const QString &name)
{
	std::lock_guard<std::mutex> g(g_lock);
	auto it = g_captures.find(name);
	if (it != g_captures.end())
		return it->second;
	auto cap = std::make_shared<Capture>();
	cap->name = name;
	if (name == desk::testDeviceName()) {
		// Eight inputs, each with its own note: easy to check the routing.
		cap->test = true;
		cap->channels = 8;
		cap->running = true;
		Capture *c = cap.get();
		// Tests: STUDIOSPACE_TEST_GAINS="0.05,1.2" scales inputs 1, 2… (too low, too loud).
		std::vector<float> gains(8, 1.0f);
		const QStringList g = qEnvironmentVariable("STUDIOSPACE_TEST_GAINS").split(',', Qt::SkipEmptyParts);
		for (int i = 0; i < g.size() && i < 8; ++i)
			gains[size_t(i)] = g[i].toFloat();
		cap->testThread = std::thread([c, gains] {
			const uint32_t n = kRate / 100;
			std::vector<float> frames(size_t(n) * c->channels);
			uint64_t t = 0;
			uint64_t next = os_gettime_ns();
			while (c->running) {
				// Inputs 1 to 4 speak in turn, 4 seconds each (like a panel);
				// inputs 5 to 8 play all the time.
				const uint32_t speaker = uint32_t(t / (uint64_t(kRate) * 4) % 4);
				for (uint32_t f = 0; f < n; ++f, ++t)
					for (uint32_t ch = 0; ch < c->channels; ++ch) {
						const float level = (ch >= 4 || ch == speaker ? 0.25f : 0.0f) * gains[ch];
						frames[size_t(f) * c->channels + ch] =
							level * float(std::sin(6.283185307179586 * 220.0 * (ch + 1) * double(t) / kRate));
					}
				c->deliver(frames.data(), n);
				next += 10000000ull;
				os_sleepto_ns(next);
			}
		});
	} else {
		ma_device_id id;
		uint32_t channels = 0;
		if (findDevice(name, &id, &channels)) {
			ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
			cfg.capture.pDeviceID = &id;
			cfg.capture.format = ma_format_f32;
			cfg.capture.channels = channels;
			cfg.capture.shareMode = ma_share_mode_shared;
			cfg.sampleRate = kRate;
			cfg.periodSizeInMilliseconds = 10;
			cfg.dataCallback = onFrames;
			cfg.pUserData = cap.get();
			if (ma_device_init(context(), &cfg, &cap->device) == MA_SUCCESS) {
				cap->opened = true;
				cap->channels = cap->device.capture.channels;
				ma_device_start(&cap->device);
			}
		}
	}
	g_captures[name] = cap;
	return cap;
}

void close(Capture *cap)
{
	if (cap->test) {
		cap->running = false;
		if (cap->testThread.joinable())
			cap->testThread.join();
	}
	if (cap->opened) {
		ma_device_uninit(&cap->device);
		cap->opened = false;
	}
}

// The libobs source: one input of a device.
struct DeskSource {
	obs_source_t *source;
	Input input;
	std::shared_ptr<Capture> capture;

	void attach(obs_data_t *s)
	{
		detach();
		input.source = source;
		input.channel = int(obs_data_get_int(s, "channel"));
		input.stereo = obs_data_get_bool(s, "stereo");
		const QString name = QString::fromUtf8(obs_data_get_string(s, "device"));
		if (name.isEmpty())
			return;
		capture = open(name);
		std::lock_guard<std::mutex> g(capture->lock);
		capture->inputs.push_back(&input);
	}

	void detach()
	{
		if (!capture)
			return;
		{
			std::lock_guard<std::mutex> g(capture->lock);
			auto &v = capture->inputs;
			v.erase(std::remove(v.begin(), v.end(), &input), v.end());
		}
		capture.reset();
	}
};

const char *deskName(void *) { return "Entrée de console"; }

void *deskCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *d = new DeskSource;
	d->source = source;
	d->attach(settings);
	return d;
}

void deskDestroy(void *data)
{
	auto *d = static_cast<DeskSource *>(data);
	d->detach();
	delete d;
}

void deskUpdate(void *data, obs_data_t *settings) { static_cast<DeskSource *>(data)->attach(settings); }

} // namespace

namespace desk {

QString testDeviceName() { return T("Console de test (8 entrées)"); }

void setTestDevice(bool on) { g_test = on; }

QVector<Device> devices()
{
	QVector<Device> out;
	if (g_test)
		out << Device{testDeviceName(), 8};
	ma_context *ctx = context();
	if (!ctx)
		return out;
	ma_device_info *infos = nullptr;
	ma_uint32 count = 0;
	if (ma_context_get_devices(ctx, nullptr, nullptr, &infos, &count) != MA_SUCCESS)
		return out;
	for (ma_uint32 i = 0; i < count; ++i) {
		ma_device_info full{};
		uint32_t best = 0;
		if (ma_context_get_device_info(ctx, ma_device_type_capture, &infos[i].id, &full) == MA_SUCCESS)
			for (ma_uint32 f = 0; f < full.nativeDataFormatCount; ++f)
				best = std::max(best, uint32_t(full.nativeDataFormats[f].channels));
		out << Device{QString::fromUtf8(infos[i].name), int(std::max<uint32_t>(best, 2))};
	}
	return out;
}

void registerSource()
{
	static obs_source_info info = {};
	info.id = "studiospace_desk_input";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = deskName;
	info.create = deskCreate;
	info.destroy = deskDestroy;
	info.update = deskUpdate;
	obs_register_source(&info);
}

obs_source_t *createInput(const QString &name, const QString &device, int channel, bool stereo)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "device", device.toUtf8().constData());
	obs_data_set_int(s, "channel", channel);
	obs_data_set_bool(s, "stereo", stereo);
	obs_source_t *src = obs_source_create("studiospace_desk_input", name.toUtf8().constData(), s, nullptr);
	obs_data_release(s);
	return src;
}

void shutdown()
{
	std::map<QString, std::shared_ptr<Capture>> all;
	{
		std::lock_guard<std::mutex> g(g_lock);
		all.swap(g_captures);
	}
	for (auto &kv : all)
		close(kv.second.get());
	if (g_context) {
		ma_context_uninit(g_context.get());
		g_context.reset();
	}
}

} // namespace desk
