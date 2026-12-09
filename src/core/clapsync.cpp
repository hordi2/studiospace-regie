#include "clapsync.h"
#include "engine.h"
#include <obs.h>
#include <util/platform.h>
#include <QImage>
#include <QMutexLocker>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
// A clap is at least this loud (linear, 1.0 = full scale), so room noise is never taken for one.
constexpr float kMinPeak = 0.05f;
}

ClapSync::ClapSync(Engine *engine, QObject *parent) : QObject(parent), m_engine(engine)
{
	m_tick = new QTimer(this);
	m_tick->setInterval(100);
	connect(m_tick, &QTimer::timeout, this, [this] {
		const qint64 left = (m_endNs - qint64(os_gettime_ns())) / 1000000;
		emit progress(int(std::max<qint64>(0, left)));
		if (left <= 0)
			finish();
	});
	m_frames = new QTimer(this);
	m_frames->setInterval(33);
	connect(m_frames, &QTimer::timeout, this, [this] {
		if (!m_camera)
			return;
		const qint64 t = qint64(os_gettime_ns());
		const QImage img = m_engine->grabSource(m_camera, 96, 54, false).convertToFormat(QImage::Format_Grayscale8);
		if (img.isNull())
			return;
		QVector<uchar> px(img.width() * img.height());
		for (int y = 0; y < img.height(); ++y)
			std::copy_n(img.constScanLine(y), img.width(), px.data() + y * img.width());
		if (m_prev.size() == px.size()) {
			double sum = 0;
			for (int i = 0; i < px.size(); ++i)
				sum += std::abs(int(px[i]) - int(m_prev[i]));
			m_motion << sum / px.size();
			m_motionNs << t;
		}
		m_prev = px;
	});
}

ClapSync::~ClapSync()
{
	stopListening();
}

void ClapSync::onAudio(void *param, obs_source_t *src, const audio_data *data, bool)
{
	auto *self = static_cast<ClapSync *>(param);
	if (!data || !data->frames || !data->data[0])
		return;
	const audio_output_info *info = audio_output_get_info(obs_get_audio());
	const double rate = info ? info->samples_per_sec : 48000;
	const float *pcm = reinterpret_cast<const float *>(data->data[0]);
	float best = 0;
	uint32_t at = 0;
	for (uint32_t i = 0; i < data->frames; ++i) {
		const float v = std::abs(pcm[i]);
		if (v > best) {
			best = v;
			at = i;
		}
	}
	QMutexLocker l(&self->m_lock);
	Peak &p = self->m_peaks[src];
	if (best > p.level) {
		p.level = best;
		p.atNs = qint64(data->timestamp) + qint64(at * 1e9 / rate);
	}
}

void ClapSync::start(obs_source_t *camera, const QVector<obs_source_t *> &mics, int ms)
{
	cancel();
	m_camera = camera;
	m_mics = mics;
	m_mics.removeAll(camera);
	m_results.clear();
	m_motion.clear();
	m_motionNs.clear();
	m_prev.clear();
	m_peaks.clear();
	m_usedPicture = false;
	m_cameraAudio = camera && (obs_source_get_output_flags(camera) & OBS_SOURCE_AUDIO);
	QVector<obs_source_t *> listen = m_mics;
	if (m_cameraAudio)
		listen << camera;
	for (obs_source_t *s : listen) {
		m_oldOffset[s] = obs_source_get_sync_offset(s);
		obs_source_set_sync_offset(s, 0);
		obs_source_add_audio_capture_callback(s, &ClapSync::onAudio, this);
	}
	m_running = true;
	m_endNs = qint64(os_gettime_ns()) + qint64(ms) * 1000000;
	m_tick->start();
	m_frames->start();
}

void ClapSync::stopListening()
{
	m_tick->stop();
	m_frames->stop();
	if (!m_running)
		return;
	m_running = false;
	for (auto it = m_oldOffset.begin(); it != m_oldOffset.end(); ++it)
		obs_source_remove_audio_capture_callback(it.key(), &ClapSync::onAudio, this);
}

void ClapSync::cancel()
{
	if (!m_running)
		return;
	stopListening();
	for (auto it = m_oldOffset.begin(); it != m_oldOffset.end(); ++it)
		obs_source_set_sync_offset(it.key(), it.value());
	m_oldOffset.clear();
}

void ClapSync::finish()
{
	stopListening();
	QHash<obs_source_t *, Peak> peaks;
	{
		QMutexLocker l(&m_lock);
		peaks = m_peaks;
	}
	// The reference time: the camera's sound, else its picture.
	qint64 ref = 0;
	if (m_cameraAudio && peaks.value(m_camera).level >= kMinPeak) {
		ref = peaks.value(m_camera).atNs;
	} else if (m_motion.size() > 4) {
		// The clap: the biggest sudden drop of motion (hands meet and stop).
		double bestDrop = 0;
		for (int i = 1; i < m_motion.size(); ++i) {
			const double drop = m_motion[i - 1] - m_motion[i];
			if (drop > bestDrop) {
				bestDrop = drop;
				ref = m_motionNs[i - 1];
			}
		}
		m_usedPicture = ref != 0;
	}
	// The camera keeps its own delay.
	if (m_oldOffset.contains(m_camera))
		obs_source_set_sync_offset(m_camera, m_oldOffset.value(m_camera));
	for (obs_source_t *mic : m_mics) {
		Result r;
		r.mic = mic;
		r.oldMs = int(m_oldOffset.value(mic) / 1000000);
		const Peak p = peaks.value(mic);
		r.heard = ref && p.level >= kMinPeak;
		r.offsetMs = r.heard ? int(std::lround((ref - p.atNs) / 1e6)) : r.oldMs;
		r.offsetMs = std::clamp(r.offsetMs, -950, 20000);
		obs_source_set_sync_offset(mic, int64_t(r.oldMs) * 1000000); // until « Appliquer »
		m_results << r;
	}
	m_oldOffset.clear();
	bool any = false;
	for (const Result &r : m_results)
		any = any || r.heard;
	emit finished(any);
}

void ClapSync::apply()
{
	for (const Result &r : m_results)
		if (r.heard)
			obs_source_set_sync_offset(r.mic, int64_t(r.offsetMs) * 1000000);
}
