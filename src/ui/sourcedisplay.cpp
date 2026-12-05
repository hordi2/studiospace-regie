#include "sourcedisplay.h"
#include "core/platform.h"
#include <QTimer>
#include <algorithm>

SourceDisplay::SourceDisplay(QWidget *parent) : QWidget(parent)
{
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_NativeWindow);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_DontCreateNativeAncestors);
	setMinimumSize(64, 36);
}

SourceDisplay::~SourceDisplay()
{
	if (m_display)
		obs_display_destroy(m_display);
	obs_weak_source_release(m_source);
}

void SourceDisplay::showProgram()
{
	m_program = true;
	setSource(nullptr);
}

void SourceDisplay::setSource(obs_source_t *s)
{
	obs_weak_source_t *old = m_source;
	m_source = s ? obs_source_get_weak_source(s) : nullptr;
	obs_weak_source_release(old);
	if (s)
		m_program = false;
}

void SourceDisplay::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	// Wait for the layout to give the widget its final size before creating
	// the native surface (some drivers keep the creation size).
	QTimer::singleShot(0, this, [this] {
		createDisplay();
		syncSize();
	});
}

void SourceDisplay::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	syncSize();
}

void SourceDisplay::createDisplay()
{
	if (m_display || !windowHandle() || !isVisible())
		return;
	const qreal dpr = devicePixelRatioF();
	gs_init_data info = {};
	info.cx = uint32_t(width() * dpr);
	info.cy = uint32_t(height() * dpr);
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
	platform::fillWindow(info.window, this);
	m_display = obs_display_create(&info, 0xFF000000);
	if (m_display)
		obs_display_add_draw_callback(m_display, &SourceDisplay::draw, this);
}

void SourceDisplay::syncSize()
{
	if (!m_display)
		return;
	const qreal dpr = devicePixelRatioF();
	obs_display_resize(m_display, uint32_t(width() * dpr), uint32_t(height() * dpr));
}

void SourceDisplay::draw(void *param, uint32_t cx, uint32_t cy)
{
	auto *self = static_cast<SourceDisplay *>(param);
	uint32_t bw, bh;
	obs_source_t *src = nullptr;
	if (self->m_program) {
		obs_video_info ovi;
		if (!obs_get_video_info(&ovi))
			return;
		bw = ovi.base_width;
		bh = ovi.base_height;
	} else {
		src = obs_weak_source_get_source(self->m_source);
		if (!src)
			return;
		bw = self->m_baseW ? self->m_baseW : obs_source_get_width(src);
		bh = self->m_baseH ? self->m_baseH : obs_source_get_height(src);
		if (!bw || !bh) {
			obs_source_release(src);
			return;
		}
	}
	const float scale = std::min(float(cx) / bw, float(cy) / bh);
	const int w = int(bw * scale), h = int(bh * scale);
	const int x = (int(cx) - w) / 2, y = (int(cy) - h) / 2;

	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
	gs_set_viewport(x, y, w, h);
	if (src)
		obs_source_video_render(src);
	else
		obs_render_main_texture();
	gs_projection_pop();
	gs_viewport_pop();
	if (src)
		obs_source_release(src);
}
