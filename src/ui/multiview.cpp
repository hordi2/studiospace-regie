#include "multiview.h"
#include "i18n.h"
#include "core/platform.h"
#include "core/studio.h"
#include "sourcedisplay.h"
#include <obs.h>
#include <QFontMetricsF>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <mutex>
#include <vector>

namespace {
const QColor kBack("#070B24"), kTile("#0D1846"), kRed("#FF3D57"), kGreen("#22C55E");
}

// The surface. Boxes are computed in widget pixels; the drawing thread reads a
// copy (in surface pixels) under a lock.
class MultiviewCanvas : public QWidget {
public:
	explicit MultiviewCanvas(Studio *studio, QWidget *parent = nullptr) : QWidget(parent), m_studio(studio)
	{
		setAttribute(Qt::WA_PaintOnScreen);
		setAttribute(Qt::WA_NativeWindow);
		setAttribute(Qt::WA_NoSystemBackground);
		setAttribute(Qt::WA_DontCreateNativeAncestors);
		setMouseTracking(false);
		setCursor(Qt::PointingHandCursor);
		connect(studio, &Studio::shotsChanged, this, [this] { relayout(); });
		connect(studio, &Studio::previewChanged, this, [this] { relayout(); });
		connect(studio, &Studio::programChanged, this, [this] { relayout(); });
		// Names change without a signal (renaming in the shot bar): repaint now and then.
		auto *t = new QTimer(this);
		connect(t, &QTimer::timeout, this, [this] { relayout(); });
		t->start(2000);
	}
	~MultiviewCanvas() override
	{
		if (m_display)
			obs_display_destroy(m_display);
		std::lock_guard<std::mutex> g(m_lock);
		obs_enter_graphics();
		gs_texture_destroy(m_chromeTex);
		obs_leave_graphics();
		for (auto &b : m_drawBoxes)
			obs_weak_source_release(b.source);
	}
	QPaintEngine *paintEngine() const override { return nullptr; }

	// Which shot is under p (widget pixels), -1 for none.
	int shotAt(const QPointF &p) const
	{
		for (int i = 0; i < m_tileRects.size(); ++i)
			if (m_tileRects[i].contains(p))
				return i;
		if (m_previewRect.contains(p))
			return m_studio->preview();
		return -1;
	}

protected:
	void showEvent(QShowEvent *e) override
	{
		QWidget::showEvent(e);
		QTimer::singleShot(0, this, [this] {
			createDisplay();
			relayout();
		});
	}
	void resizeEvent(QResizeEvent *e) override
	{
		QWidget::resizeEvent(e);
		if (m_display) {
			const qreal dpr = devicePixelRatioF();
			obs_display_resize(m_display, uint32_t(width() * dpr), uint32_t(height() * dpr));
		}
		relayout();
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		const int i = shotAt(e->position());
		if (i >= 0)
			m_studio->setPreview(i);
	}
	void mouseDoubleClickEvent(QMouseEvent *e) override
	{
		const int i = shotAt(e->position());
		if (i >= 0) {
			m_studio->setPreview(i);
			m_studio->cut();
		}
	}

private:
	struct Box {
		obs_weak_source_t *source = nullptr; // nullptr + program = the programme
		bool program = false;
		int x = 0, y = 0, w = 0, h = 0;      // surface pixels
	};

	void createDisplay()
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
		const QRgb bg = kBack.rgb();
		m_display = obs_display_create(&info, 0xFF000000u | (qBlue(bg) << 16) | (qGreen(bg) << 8) | qRed(bg));
		if (m_display)
			obs_display_add_draw_callback(m_display, &MultiviewCanvas::draw, this);
	}

	// Places every box, paints the frames and names, hands both to the drawing thread.
	void relayout()
	{
		const qreal dpr = devicePixelRatioF();
		const QRectF all = QRectF(rect()).adjusted(14, 14, -14, -14);
		if (all.width() < 50 || all.height() < 50)
			return;
		const auto &shots = m_studio->shots();
		const int n = int(shots.size());
		const int cols = n <= 8 ? 4 : n <= 15 ? 5 : 6;
		const int rows = std::max(1, (n + cols - 1) / cols);
		const double gap = 12, tileGap = 10;
		const double topH = (all.height() - gap) * 5.0 / 11.0;
		const QRectF top(all.left(), all.top(), all.width(), topH);
		const QRectF grid(all.left(), top.bottom() + gap, all.width(), all.height() - topH - gap);

		QImage chrome(QSize(int(width() * dpr), int(height() * dpr)), QImage::Format_ARGB32_Premultiplied);
		chrome.setDevicePixelRatio(dpr);
		chrome.fill(kBack);
		QPainter p(&chrome);
		p.setRenderHint(QPainter::Antialiasing);

		std::vector<Box> boxes;
		auto hole = [&](const QRectF &r, double radius) {
			// Clears the video area: libobs's picture shows through.
			QPainterPath path;
			path.addRoundedRect(r, radius, radius);
			p.setCompositionMode(QPainter::CompositionMode_Clear);
			p.fillPath(path, Qt::transparent);
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		};
		auto addBox = [&](obs_source_t *src, bool program, const QRectF &r) {
			Box b;
			b.source = src ? obs_source_get_weak_source(src) : nullptr;
			b.program = program;
			b.x = int(r.x() * dpr);
			b.y = int(r.y() * dpr);
			b.w = int(r.width() * dpr);
			b.h = int(r.height() * dpr);
			boxes.push_back(b);
		};
		QFont badgeFont("DM Sans");
		badgeFont.setPixelSize(11);
		badgeFont.setWeight(QFont::Bold);
		QFont nameFont("Sora");
		nameFont.setPixelSize(13);
		nameFont.setWeight(QFont::Bold);

		// Programme and preview, large.
		const double bigW = (top.width() - gap) / 2;
		for (int k = 0; k < 2; ++k) {
			const QRectF f(top.left() + k * (bigW + gap), top.top(), bigW, top.height());
			p.setPen(Qt::NoPen);
			p.setBrush(Qt::black);
			p.drawRoundedRect(f, 16, 16);
			const QString badge = k == 0 ? T("●  PROGRAMME") : T("APERÇU");
			p.setFont(badgeFont);
			const QRectF br(f.left() + 11, f.top() + 9, QFontMetricsF(badgeFont).horizontalAdvance(badge) + 20, 18);
			p.setBrush(k == 0 ? kRed : kGreen);
			p.drawRoundedRect(br, 9, 9);
			p.setPen(k == 0 ? Qt::white : kBack);
			p.drawText(br, Qt::AlignCenter, badge);
			const QRectF video = f.adjusted(11, 33, -11, -11);
			hole(video, 4);
			p.setPen(QPen(k == 0 ? kRed : kGreen, 3));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(f.adjusted(1.5, 1.5, -1.5, -1.5), 16, 16);
			if (k == 0)
				addBox(nullptr, true, video);
			else
				addBox(m_studio->shotSource(m_studio->preview()), false, video);
			if (k == 1)
				m_previewRect = video;
		}

		// Every shot.
		m_tileRects.clear();
		const double tw = (grid.width() - (cols - 1) * tileGap) / cols;
		const double th = std::min((grid.height() - (rows - 1) * tileGap) / rows, tw * 9.0 / 16.0 + 34);
		for (int i = 0; i < n; ++i) {
			const QRectF f(grid.left() + (i % cols) * (tw + tileGap), grid.top() + (i / cols) * (th + tileGap), tw, th);
			m_tileRects << f;
			const char *state = i == m_studio->program() ? "program" : i == m_studio->preview() ? "preview" : "";
			p.setPen(Qt::NoPen);
			p.setBrush(kTile);
			p.drawRoundedRect(f, 12, 12);
			const QRectF video = f.adjusted(8, 8, -8, -28);
			p.setBrush(Qt::black);
			p.drawRect(video);
			hole(video, 2);
			p.setPen(Qt::white);
			p.setFont(nameFont);
			const QRectF nameRect(f.left() + 10, video.bottom() + 3, f.width() - 20, 22);
			p.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
				   QFontMetricsF(nameFont).elidedText(QString("%1  ·  %2").arg(i + 1).arg(shots[i].name),
								    Qt::ElideRight, nameRect.width()));
			if (*state) {
				p.setPen(QPen(QString(state) == "program" ? kRed : kGreen, 3));
				p.setBrush(Qt::NoBrush);
				p.drawRoundedRect(f.adjusted(1.5, 1.5, -1.5, -1.5), 12, 12);
			}
			addBox(m_studio->shotSource(i), false, video);
		}
		p.end();

		{
			std::lock_guard<std::mutex> g(m_lock);
			m_drawBoxes.swap(boxes);
			m_pendingChrome = chrome;
			m_chromeDirty = true;
		}
		for (auto &b : boxes) // the previous boxes
			obs_weak_source_release(b.source);
	}

	static void draw(void *param, uint32_t cx, uint32_t cy)
	{
		auto *self = static_cast<MultiviewCanvas *>(param);
		std::lock_guard<std::mutex> g(self->m_lock);
		if (self->m_chromeDirty) {
			const QImage &img = self->m_pendingChrome;
			const uint8_t *bits = img.constBits();
			if (self->m_chromeTex && (gs_texture_get_width(self->m_chromeTex) != uint32_t(img.width()) ||
						  gs_texture_get_height(self->m_chromeTex) != uint32_t(img.height()))) {
				gs_texture_destroy(self->m_chromeTex);
				self->m_chromeTex = nullptr;
			}
			if (!self->m_chromeTex)
				self->m_chromeTex = gs_texture_create(uint32_t(img.width()), uint32_t(img.height()), GS_BGRA, 1,
								      &bits, GS_DYNAMIC);
			else
				gs_texture_set_image(self->m_chromeTex, bits, uint32_t(img.bytesPerLine()), false);
			self->m_chromeDirty = false;
		}
		for (const Box &b : self->m_drawBoxes) {
			if (b.program) {
				displaydraw::program(b.x, b.y, b.w, b.h);
				continue;
			}
			obs_source_t *src = obs_weak_source_get_source(b.source);
			if (!src)
				continue;
			displaydraw::source(src, obs_source_get_width(src), obs_source_get_height(src), b.x, b.y, b.w, b.h);
			obs_source_release(src);
		}
		if (!self->m_chromeTex)
			return;
		// Frames and names on top (Qt paints premultiplied alpha).
		gs_viewport_push();
		gs_projection_push();
		gs_ortho(0.0f, float(cx), 0.0f, float(cy), -100.0f, 100.0f);
		gs_set_viewport(0, 0, int(cx), int(cy));
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), self->m_chromeTex);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(self->m_chromeTex, 0, cx, cy);
		gs_blend_state_pop();
		gs_projection_pop();
		gs_viewport_pop();
	}

	Studio *m_studio;
	obs_display_t *m_display = nullptr;
	QVector<QRectF> m_tileRects;
	QRectF m_previewRect;

	std::mutex m_lock; // what the drawing thread reads
	std::vector<Box> m_drawBoxes;
	QImage m_pendingChrome;
	bool m_chromeDirty = false;
	gs_texture_t *m_chromeTex = nullptr;
};

MultiviewWindow::MultiviewWindow(Studio *studio, QWidget *parent) : QWidget(parent, Qt::Window), m_studio(studio)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(T("StudioSpace · Multiview"));
	setStyleSheet("background: #070B24;");
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	m_canvas = new MultiviewCanvas(studio);
	root->addWidget(m_canvas);
}

void MultiviewWindow::keyPressEvent(QKeyEvent *e)
{
	const int k = e->key();
	if (k >= Qt::Key_1 && k <= Qt::Key_9)
		m_studio->setPreview(k - Qt::Key_1);
	else if (k == Qt::Key_Space)
		m_studio->cut();
	else if (k == Qt::Key_Return || k == Qt::Key_Enter)
		m_studio->autoTransition();
	else if (k == Qt::Key_Escape && isFullScreen())
		showNormal();
	else
		QWidget::keyPressEvent(e);
}

void MultiviewWindow::placeOn(QScreen *screen, bool fullScreen)
{
	if (screen) {
		setGeometry(screen->availableGeometry().adjusted(40, 40, -40, -40));
		setScreen(screen);
	} else {
		resize(1400, 860);
	}
	if (fullScreen)
		showFullScreen();
	else
		showMaximized();
	raise();
	activateWindow();
}
