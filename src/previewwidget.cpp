#include "previewwidget.h"
#include "platform.h"
#include <QResizeEvent>
#include <algorithm>

PreviewWidget::PreviewWidget(QWidget *parent) : QWidget(parent)
{
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_NativeWindow);
	setAttribute(Qt::WA_NoSystemBackground);
	setMinimumSize(320, 180);
}

PreviewWidget::~PreviewWidget()
{
	if (m_display)
		obs_display_destroy(m_display);
}

void PreviewWidget::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	createDisplay();
	syncSize();
}

void PreviewWidget::createDisplay()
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
	m_display = obs_display_create(&info, 0xFF070B24); // night background
	if (m_display)
		obs_display_add_draw_callback(m_display, &PreviewWidget::draw, this);
}

void PreviewWidget::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	createDisplay();
	syncSize();
}

// The native surface can be created before the layout gives the widget its
// final size, so the display is resized on every show and resize.
void PreviewWidget::syncSize()
{
	if (!m_display)
		return;
	const qreal dpr = devicePixelRatioF();
	obs_display_resize(m_display, uint32_t(width() * dpr), uint32_t(height() * dpr));
}

// Letterboxes the 16:9 program inside the widget.
void PreviewWidget::draw(void *, uint32_t cx, uint32_t cy)
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;
	const float scale = std::min(float(cx) / ovi.base_width, float(cy) / ovi.base_height);
	const int w = int(ovi.base_width * scale), h = int(ovi.base_height * scale);
	const int x = (int(cx) - w) / 2, y = (int(cy) - h) / 2;

	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, float(ovi.base_width), 0.0f, float(ovi.base_height), -100.0f, 100.0f);
	gs_set_viewport(x, y, w, h);
	obs_render_main_texture();
	gs_projection_pop();
	gs_viewport_pop();
}
