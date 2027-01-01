#include "sourcedisplay.h"
#include "core/platform.h"
#include <QEvent>
#include <QSet>
#include <QWindow>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace {

// ---- Shared picture of each source, drawn once per frame -------------------
// Everything below runs in the libobs graphics thread (draw callbacks), except
// releaseAll which takes the graphics context itself.
struct Shared {
	gs_texrender_t *tex = nullptr;
	uint64_t frame = 0;          // frame time the picture was drawn for
	uint32_t w = 0, h = 0;       // size of the picture
	uint32_t wantW = 0, wantH = 0;   // largest screen asking, this frame
	uint32_t nextW = 0, nextH = 0;   // largest screen asking, being counted
	uint64_t countedFor = 0;
	uint64_t lastUse = 0;
	int requests = 0, prevRequests = 0; // screens asking this frame / the previous one
};
std::mutex g_lock;
std::atomic<uint64_t> g_asked{0}, g_drawn{0};
std::unordered_map<obs_source_t *, Shared> g_shared;

// Draws src into its shared picture (once per frame), returns the texture.
gs_texture_t *sharedPicture(obs_source_t *src, uint32_t bw, uint32_t bh, uint32_t needW, uint32_t needH)
{
	const uint64_t now = obs_get_video_frame_time();
	Shared &s = g_shared[src];
	// The size is the largest one any screen asked for during the previous
	// frame (screens draw one after the other), never more than the source.
	if (s.countedFor != now) {
		if (s.countedFor) {
			s.wantW = s.nextW, s.wantH = s.nextH;
			s.prevRequests = s.requests;
		}
		s.nextW = s.nextH = 0;
		s.requests = 0;
		s.countedFor = now;
	}
	++s.requests;
	s.nextW = std::max(s.nextW, needW);
	s.nextH = std::max(s.nextH, needH);
	s.lastUse = now;
	uint32_t w = std::min(bw, std::max({s.wantW, needW, 16u}));
	uint32_t h = std::min(bh, std::max({s.wantH, needH, 16u}));
	// Keep the source's shape exactly.
	const float k = std::min(float(w) / bw, float(h) / bh);
	w = std::max(1u, uint32_t(bw * k + 0.5f));
	h = std::max(1u, uint32_t(bh * k + 0.5f));
	// Shown in one place only: drawing it straight is cheaper than a copy.
	if (s.prevRequests < 2 && s.requests < 2)
		return nullptr;
	const bool bigger = w > s.w || h > s.h;
	if (s.tex && s.frame == now && !bigger)
		return gs_texrender_get_texture(s.tex);
	if (!s.tex)
		s.tex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	++g_drawn;
	gs_texrender_reset(s.tex);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	if (gs_texrender_begin(s.tex, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
		obs_source_video_render(src);
		gs_texrender_end(s.tex);
	}
	gs_blend_state_pop();
	s.frame = now;
	s.w = w;
	s.h = h;
	return gs_texrender_get_texture(s.tex);
}

// Pictures of sources no screen asked for in a while (about 2 s) go.
void dropUnused()
{
	const uint64_t now = obs_get_video_frame_time();
	for (auto it = g_shared.begin(); it != g_shared.end();) {
		if (now - it->second.lastUse > 2000000000ULL) {
			gs_texrender_destroy(it->second.tex);
			it = g_shared.erase(it);
		} else {
			++it;
		}
	}
}

QSet<SourceDisplay *> &all()
{
	static QSet<SourceDisplay *> set;
	return set;
}

} // namespace

// One shared timer checks, 4 times a second, which displays can be seen.
static QTimer *s_visTimer = nullptr;

SourceDisplay::SourceDisplay(QWidget *parent) : QWidget(parent)
{
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_NativeWindow);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_DontCreateNativeAncestors);
	setMinimumSize(64, 36);
	all().insert(this);
	if (!s_visTimer) {
		s_visTimer = new QTimer;
		s_visTimer->setInterval(250);
		QObject::connect(s_visTimer, &QTimer::timeout, [] {
			for (SourceDisplay *d : all()) {
				d->updateEnabled();
				d->keepInPlace();
			}
		});
		s_visTimer->start();
	}
}

SourceDisplay::~SourceDisplay()
{
	all().remove(this);
	if (m_display)
		obs_display_destroy(m_display);
	obs_weak_source_release(m_source);
}

int SourceDisplay::activeCount()
{
	int n = 0;
	for (SourceDisplay *d : all())
		n += d->m_display && d->m_enabled;
	return n;
}

int SourceDisplay::totalCount()
{
	int n = 0;
	for (SourceDisplay *d : all())
		n += d->m_display != nullptr;
	return n;
}

void SourceDisplay::showProgram()
{
	m_program = true;
	setSource(nullptr);
}

void SourceDisplay::setSource(obs_source_t *s)
{
	// The graphics thread may be reading m_source right now (draw): swap it
	// under the lock, so it never takes a reference on a released pointer.
	obs_weak_source_t *fresh = s ? obs_source_get_weak_source(s) : nullptr;
	obs_weak_source_t *old = nullptr;
	{
		std::lock_guard<std::mutex> g(m_srcLock);
		old = m_source;
		m_source = fresh;
		if (s)
			m_program = false;
	}
	obs_weak_source_release(old);
}

void SourceDisplay::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	// Wait for the layout to give the widget its final size before creating
	// the native surface (some drivers keep the creation size).
	QTimer::singleShot(0, this, [this] {
		createDisplay();
		syncSize();
		updateEnabled();
		watchAncestors();
		keepInPlace();
	});
}

// The picture is a native surface of its own. When a parent moves inside the
// window (a column that grows when a list fills, a panel that slides in), Qt
// on macOS does not always move that surface with it: the picture then shows
// beside its frame. Every move or resize of a parent puts it back in place.
void SourceDisplay::watchAncestors()
{
	for (QWidget *w = parentWidget(); w; w = w->parentWidget()) {
		w->removeEventFilter(this);
		w->installEventFilter(this);
		if (w->isWindow())
			break;
	}
}

bool SourceDisplay::eventFilter(QObject *o, QEvent *e)
{
	switch (e->type()) {
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::LayoutRequest:
	case QEvent::Show:
		if (!m_placePending) {
			m_placePending = true;
			QTimer::singleShot(0, this, [this] {
				m_placePending = false;
				keepInPlace();
			});
		}
		break;
	case QEvent::ParentChange:
		QTimer::singleShot(0, this, [this] { watchAncestors(); });
		break;
	default:
		break;
	}
	return QWidget::eventFilter(o, e);
}

void SourceDisplay::keepInPlace()
{
	QWindow *own = windowHandle();
	QWidget *top = window();
	if (!own || !top || top == this || !isVisible())
		return;
	const QPoint at = mapTo(top, QPoint(0, 0));
	const QRect want(at, size());
	if (at == m_placedAt && own->geometry() == want)
		return;
	m_placedAt = at;
	// The native surface is placed in the top-level window's coordinates.
	if (own->geometry() != want)
		own->setGeometry(want);
}

void SourceDisplay::hideEvent(QHideEvent *e)
{
	QWidget::hideEvent(e);
	updateEnabled();
}

void SourceDisplay::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	syncSize();
}

void SourceDisplay::updateEnabled()
{
	if (!m_display)
		return;
	const QWidget *win = window();
	const bool on = isVisible() && win && !win->isMinimized() && !visibleRegion().isEmpty();
	if (on != m_enabled) {
		m_enabled = on;
		obs_display_set_enabled(m_display, on);
	}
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
	m_enabled = true;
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
		bw = bh = 0;
	} else {
		{
			std::lock_guard<std::mutex> g(self->m_srcLock);
			src = obs_weak_source_get_source(self->m_source);
		}
		if (!src)
			return;
		const uint32_t fw = self->m_baseW, fh = self->m_baseH;
		bw = fw ? fw : obs_source_get_width(src);
		bh = fh ? fh : obs_source_get_height(src);
		if (!bw || !bh) {
			obs_source_release(src);
			return;
		}
	}
	if (src) {
		displaydraw::source(src, bw, bh, 0, 0, int(cx), int(cy));
		obs_source_release(src);
	} else {
		displaydraw::program(0, 0, int(cx), int(cy));
	}
}

namespace displaydraw {

static void fitBox(uint32_t bw, uint32_t bh, int &x, int &y, int &w, int &h)
{
	const float scale = std::min(float(w) / bw, float(h) / bh);
	const int fw = int(bw * scale), fh = int(bh * scale);
	x += (w - fw) / 2;
	y += (h - fh) / 2;
	w = fw;
	h = fh;
}

void program(int x, int y, int w, int h)
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || w <= 0 || h <= 0)
		return;
	const uint32_t bw = ovi.base_width, bh = ovi.base_height;
	fitBox(bw, bh, x, y, w, h);
	// The programme is already drawn once per frame by libobs.
	gs_viewport_push();
	gs_projection_push();
	gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
	gs_set_viewport(x, y, w, h);
	obs_render_main_texture();
	gs_projection_pop();
	gs_viewport_pop();
}

void source(obs_source_t *src, uint32_t bw, uint32_t bh, int x, int y, int w, int h)
{
	if (!src || !bw || !bh || w <= 0 || h <= 0)
		return;
	++g_asked;
	fitBox(bw, bh, x, y, w, h);
	if (w <= 0 || h <= 0)
		return;
	gs_texture_t *tex = nullptr;
	{
		std::lock_guard<std::mutex> g(g_lock);
		gs_viewport_push();
		gs_projection_push();
		tex = sharedPicture(src, bw, bh, uint32_t(w), uint32_t(h));
		gs_projection_pop();
		gs_viewport_pop();
		static uint64_t lastSweep = 0;
		const uint64_t now = obs_get_video_frame_time();
		if (now - lastSweep > 1000000000ULL) {
			lastSweep = now;
			dropUnused();
		}
	}
	gs_viewport_push();
	gs_projection_push();
	gs_set_viewport(x, y, w, h);
	if (!tex) {
		++g_drawn;
		gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
		obs_source_video_render(src);
	} else {
		gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_eparam_t *image = gs_effect_get_param_by_name(effect, "image");
		gs_effect_set_texture(image, tex);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(tex, 0, uint32_t(w), uint32_t(h));
		gs_blend_state_pop();
	}
	gs_projection_pop();
	gs_viewport_pop();
}

void counters(uint64_t &asked, uint64_t &drawn)
{
	asked = g_asked;
	drawn = g_drawn;
}

} // namespace displaydraw
