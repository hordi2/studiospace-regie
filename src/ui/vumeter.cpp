#include "vumeter.h"
#include "theme.h"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

static constexpr float kFloorDb = -60.0f;

static float toLevel(float db)
{
	if (!std::isfinite(db) || db <= kFloorDb)
		return 0.0f;
	return std::clamp((db - kFloorDb) / -kFloorDb, 0.0f, 1.0f);
}

VuMeter::VuMeter(QWidget *parent) : QWidget(parent)
{
	setMinimumSize(10, 80);
	startTimer(33);
}

VuMeter::~VuMeter()
{
	attach(nullptr);
}

void VuMeter::attach(obs_source_t *source)
{
	if (m_meter) {
		obs_volmeter_remove_callback(m_meter, &VuMeter::onLevels, this);
		obs_volmeter_destroy(m_meter);
		m_meter = nullptr;
	}
	m_peakDb = -100.0f;
	if (!source || !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
		return;
	m_meter = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_attach_source(m_meter, source);
	obs_volmeter_add_callback(m_meter, &VuMeter::onLevels, this);
}

void VuMeter::onLevels(void *data, const float *, const float peak[MAX_AUDIO_CHANNELS], const float *)
{
	auto *self = static_cast<VuMeter *>(data);
	self->m_peakDb = std::max(peak[0], peak[1]);
}

void VuMeter::timerEvent(QTimerEvent *)
{
	const float target = toLevel(m_peakDb.load());
	// Fast attack, slow release, like a hardware meter.
	m_shown = target > m_shown ? target : std::max(target, m_shown - 0.03f);
	if (m_shown >= m_hold) {
		m_hold = m_shown;
		m_holdFrames = 45;
	} else if (--m_holdFrames < 0) {
		m_hold = std::max(m_shown, m_hold - 0.02f);
	}
	update();
}

void VuMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const qreal w = std::min<qreal>(width(), 10.0);
	const QRectF track((width() - w) / 2, 0, w, height());
	const qreal r = w / 2;

	QPainterPath clip;
	clip.addRoundedRect(track, r, r);
	p.fillPath(clip, QColor(126, 166, 255, 46));

	if (m_shown > 0.0f) {
		const qreal fillH = track.height() * m_shown;
		const QRectF fill(track.left(), track.bottom() - fillH, w, fillH);
		QLinearGradient g(fill.bottomLeft(), fill.topLeft());
		g.setColorAt(0.0, theme::Green);
		g.setColorAt(1.0, m_shown > 0.6f ? theme::Yellow : QColor("#9BE03A"));
		p.setClipPath(clip);
		p.fillRect(fill, g);
		p.setClipping(false);
	}
	if (m_hold > 0.02f) {
		const qreal y = track.bottom() - track.height() * m_hold;
		p.fillRect(QRectF(track.left() - 2, y - 1, w + 4, 2), theme::Yellow);
	}
}
