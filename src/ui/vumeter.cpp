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
	m_watching = false;
	if (!source || !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
		return;
	m_watching = true;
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
	const float db = m_peakDb.load();
	const float target = toLevel(db);
	if (m_watching) {
		m_watch.feed(db);
		if (m_watch.state() != m_lastAlert) {
			m_lastAlert = m_watch.state();
			emit alertChanged(m_lastAlert);
		}
	}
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
	const bool flat = width() > height(); // horizontal bar (régie's bottom strip)
	const qreal w = std::min<qreal>(flat ? height() : width(), flat ? 8.0 : 10.0);
	const QRectF track = flat ? QRectF(0, (height() - w) / 2, width(), w) : QRectF((width() - w) / 2, 0, w, height());
	const qreal r = w / 2;

	QPainterPath clip;
	clip.addRoundedRect(track, r, r);
	p.fillPath(clip, theme::Track);

	if (m_shown > 0.0f) {
		QRectF fill;
		QLinearGradient g;
		if (flat) {
			const qreal fillW = track.width() * m_shown;
			fill = QRectF(track.left(), track.top(), fillW, w);
			g = QLinearGradient(fill.topLeft(), fill.topRight());
		} else {
			const qreal fillH = track.height() * m_shown;
			fill = QRectF(track.left(), track.bottom() - fillH, w, fillH);
			g = QLinearGradient(fill.bottomLeft(), fill.topLeft());
		}
		g.setColorAt(0.0, theme::Green);
		g.setColorAt(1.0, m_shown > 0.6f ? theme::Yellow : QColor("#9BE03A"));
		p.setClipPath(clip);
		p.fillRect(fill, g);
		p.setClipping(false);
	}
	if (m_hold > 0.02f) {
		if (flat) {
			const qreal x = track.left() + track.width() * m_hold;
			p.fillRect(QRectF(x - 1, track.top() - 2, 2, w + 4), theme::Yellow);
		} else {
			const qreal y = track.bottom() - track.height() * m_hold;
			p.fillRect(QRectF(track.left() - 2, y - 1, w + 4, 2), theme::Yellow);
		}
	}
}
