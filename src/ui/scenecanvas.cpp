#include "scenecanvas.h"
#include "core/studio.h"
#include "core/framesource.h"
#include "ui/i18n.h"
#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include "safecursor.h"
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QThread>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstring>

static constexpr double kHandle = 7.0;   // handle half size, widget pixels
static constexpr double kRotGap = 34.0;  // distance of the turn handle above the box
static constexpr double kSnap = 9.0;     // snapping distance, widget pixels
static const QColor kAccent(0x1A, 0x5B, 0xFF);
static const QColor kGuide(0xFF, 0x8A, 0x3D);

SceneCanvas::SceneCanvas(Studio *studio, QWidget *parent) : QWidget(parent), m_studio(studio)
{
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	m_W = ovi.base_width ? ovi.base_width : 1920;
	m_H = ovi.base_height ? ovi.base_height : 1080;
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setAcceptDrops(true);
	setMinimumSize(480, 270);
	setAttribute(Qt::WA_OpaquePaintEvent);
	obs_add_main_render_callback(&SceneCanvas::renderCallback, this);
	connect(&m_repaint, &QTimer::timeout, this, [this] {
		QMutexLocker l(&m_imgLock);
		if (m_fresh) {
			m_fresh = false;
			l.unlock();
			update();
		}
	});
	m_repaint.start(33);
	connect(studio, &Studio::sceneChanged, this, [this](int s) {
		if (s != m_shot || !m_selected)
			return;
		if (!items().contains(m_selected))
			select(nullptr);
	});
	connect(studio, &Studio::shotsChanged, this, [this] {
		if (m_shot >= m_studio->shots().size())
			setShot(-1);
		else
			pickScene();
	});
}

void SceneCanvas::pickScene()
{
	obs_source_t *src = m_studio->shotSource(m_shot);
	obs_weak_source_t *fresh = src ? obs_source_get_weak_source(src) : nullptr;
	obs_weak_source_t *old = nullptr;
	{
		QMutexLocker l(&m_sceneLock);
		old = m_scene;
		m_scene = fresh;
	}
	obs_weak_source_release(old);
}

SceneCanvas::~SceneCanvas()
{
	obs_remove_main_render_callback(&SceneCanvas::renderCallback, this);
	obs_weak_source_release(m_scene);
	obs_enter_graphics();
	gs_texrender_destroy(m_texrender);
	gs_stagesurface_destroy(m_stage);
	obs_leave_graphics();
	if (m_selected)
		obs_sceneitem_release(m_selected);
}

void SceneCanvas::setShot(int shot)
{
	select(nullptr);
	m_shot = shot;
	pickScene();
	m_undo.clear();
	m_redo.clear();
	{
		QMutexLocker l(&m_imgLock);
		m_image = QImage();
	}
	update();
}

void SceneCanvas::select(obs_sceneitem_t *item)
{
	if (item == m_selected)
		return;
	if (item)
		obs_sceneitem_addref(item);
	if (m_selected)
		obs_sceneitem_release(m_selected);
	m_selected = item;
	emit selectionChanged(item);
	update();
}

// ---------------------------------------------------------------------------
// Picture from libobs.

void SceneCanvas::renderCallback(void *param, uint32_t, uint32_t)
{
	static_cast<SceneCanvas *>(param)->grab();
}

void SceneCanvas::grab()
{
	// Graphics thread: never reads the list of scenes, which the UI changes.
	obs_source_t *scene = nullptr;
	{
		QMutexLocker l(&m_sceneLock);
		scene = obs_weak_source_get_source(m_scene);
	}
	if (!scene)
		return;
	grabScene(scene);
	obs_source_release(scene);
}

void SceneCanvas::grabScene(obs_source_t *scene)
{
	// Read back last frame's copy first: the GPU had a whole frame to make it.
	if (m_staged && m_stage) {
		uint8_t *data = nullptr;
		uint32_t linesize = 0;
		if (gs_stagesurface_map(m_stage, &data, &linesize)) {
			QImage img(int(m_stageW), int(m_stageH), QImage::Format_RGBA8888_Premultiplied);
			for (uint32_t y = 0; y < m_stageH; ++y)
				memcpy(img.scanLine(int(y)), data + size_t(y) * linesize, size_t(m_stageW) * 4);
			gs_stagesurface_unmap(m_stage);
			QMutexLocker l(&m_imgLock);
			m_image = img;
			m_fresh = true;
		}
		m_staged = false;
	}
	const uint32_t w = m_grabW, h = m_grabH;
	if (!m_texrender)
		m_texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	if (!m_stage || m_stageW != w || m_stageH != h) {
		gs_stagesurface_destroy(m_stage);
		m_stage = gs_stagesurface_create(w, h, GS_RGBA);
		m_stageW = w;
		m_stageH = h;
	}
	gs_texrender_reset(m_texrender);
	if (!gs_texrender_begin(m_texrender, w, h))
		return;
	vec4 clear;
	vec4_set(&clear, 0.03f, 0.04f, 0.10f, 1.0f);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(m_W), 0.0f, float(m_H), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_video_render(scene);
	gs_blend_state_pop();
	gs_texrender_end(m_texrender);
	gs_stage_texture(m_stage, gs_texrender_get_texture(m_texrender));
	m_staged = true;
}

bool SceneCanvas::waitFrame(int ms)
{
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < ms) {
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
		{
			QMutexLocker l(&m_imgLock);
			if (!m_image.isNull() && t.elapsed() > 600)
				return true;
		}
		QThread::msleep(15);
	}
	return false;
}

// ---------------------------------------------------------------------------
// Geometry.

QRectF SceneCanvas::pictureRect() const
{
	const double m = 18;
	const double aw = width() - 2 * m, ah = height() - 2 * m;
	const double k = std::min(aw / m_W, ah / m_H);
	const double w = m_W * k, h = m_H * k;
	return QRectF((width() - w) / 2, (height() - h) / 2, w, h);
}

QPointF SceneCanvas::toCanvas(const QPointF &p) const
{
	const QRectF r = pictureRect();
	return QPointF((p.x() - r.x()) * m_W / r.width(), (p.y() - r.y()) * m_H / r.height());
}

QPointF SceneCanvas::toWidget(const QPointF &c) const
{
	const QRectF r = pictureRect();
	return QPointF(r.x() + c.x() * r.width() / m_W, r.y() + c.y() * r.height() / m_H);
}

SceneCanvas::Box SceneCanvas::boxOf(obs_sceneitem_t *item)
{
	matrix4 m;
	obs_sceneitem_get_box_transform(item, &m);
	return Box{QPointF(m.t.x, m.t.y), QPointF(m.x.x, m.x.y), QPointF(m.y.x, m.y.y)};
}

QVector<obs_sceneitem_t *> SceneCanvas::items() const
{
	QVector<obs_sceneitem_t *> v;
	obs_source_t *src = m_studio->shotSource(m_shot);
	obs_scene_t *scene = src ? obs_scene_from_source(src) : nullptr;
	if (!scene)
		return v;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *it, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(it);
			return true;
		},
		&v);
	return v;
}

static bool inside(const QPointF &p0, const QPointF &ux, const QPointF &uy, const QPointF &p, double *u = nullptr,
		   double *v = nullptr)
{
	const double det = ux.x() * uy.y() - ux.y() * uy.x();
	if (std::abs(det) < 1e-6)
		return false;
	const QPointF d = p - p0;
	const double a = (d.x() * uy.y() - d.y() * uy.x()) / det;
	const double b = (ux.x() * d.y() - ux.y() * d.x()) / det;
	if (u)
		*u = a;
	if (v)
		*v = b;
	return a >= 0 && a <= 1 && b >= 0 && b <= 1;
}

obs_sceneitem_t *SceneCanvas::itemAt(const QPointF &c) const
{
	const auto list = items();
	for (int i = int(list.size()) - 1; i >= 0; --i) {
		obs_sceneitem_t *it = list[i];
		if (!obs_sceneitem_visible(it))
			continue;
		const Box b = boxOf(it);
		if (inside(b.p0, b.ux, b.uy, c))
			return it;
	}
	return nullptr;
}

// Handles: 0 top-left, 1 top, 2 top-right, 3 right, 4 bottom-right, 5 bottom,
// 6 bottom-left, 7 left; 8 = turn.
QPointF SceneCanvas::handleUV(int h) const
{
	static const double uv[8][2] = {{0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5}};
	return QPointF(uv[h][0], uv[h][1]);
}

int SceneCanvas::handleAt(const QPointF &wp) const
{
	if (!m_selected || obs_sceneitem_locked(m_selected))
		return -1;
	const Box b = boxOf(m_selected);
	// Turn handle: above the top side, away from the centre.
	const QPointF top = toWidget(b.at(0.5, 0));
	QPointF up = top - toWidget(b.center());
	const double len = std::hypot(up.x(), up.y());
	up = len > 0.1 ? up / len : QPointF(0, -1);
	const QPointF rot = top + up * kRotGap;
	if (std::hypot(wp.x() - rot.x(), wp.y() - rot.y()) <= kHandle + 4)
		return 8;
	for (int h = 0; h < 8; ++h) {
		const QPointF uv = handleUV(h);
		const QPointF p = toWidget(b.at(uv.x(), uv.y()));
		if (std::abs(wp.x() - p.x()) <= kHandle + 3 && std::abs(wp.y() - p.y()) <= kHandle + 3)
			return h;
	}
	return -1;
}

// Changes the pointer only when its shape changes, and only to a shape that
// is safe on macOS 27 (see safecursor.h: this is where the app closed).
void SceneCanvas::setShape(Qt::CursorShape s)
{
	s = safeCursor(s);
	if (testAttribute(Qt::WA_SetCursor) && cursor().shape() == s)
		return;
	setCursor(s);
}

void SceneCanvas::updateCursor(const QPointF &wp, Qt::KeyboardModifiers mods)
{
	const int h = handleAt(wp);
	m_hover = h;
	if (h == 8) {
		setShape(Qt::CrossCursor);
		return;
	}
	if (h >= 0) {
		if ((mods & Qt::AltModifier) && h % 2 == 1) {
			setShape(Qt::SplitHCursor);
			return;
		}
		// Pick the arrow closest to the handle's direction on screen.
		const Box b = boxOf(m_selected);
		const QPointF uv = handleUV(h);
		const QPointF d = toWidget(b.at(uv.x(), uv.y())) - toWidget(b.center());
		double a = std::atan2(d.y(), d.x()) * 180 / M_PI;
		a = std::fmod(a + 360 + 22.5, 180);
		static const Qt::CursorShape shapes[] = {Qt::SizeHorCursor, Qt::SizeFDiagCursor, Qt::SizeVerCursor,
							 Qt::SizeBDiagCursor};
		setShape(shapes[int(a / 45) % 4]);
		return;
	}
	obs_sceneitem_t *it = itemAt(toCanvas(wp));
	setShape(it && !obs_sceneitem_locked(it) ? Qt::SizeAllCursor : Qt::ArrowCursor);
}

// ---------------------------------------------------------------------------
// Drawing.

void SceneCanvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.fillRect(rect(), QColor(0x07, 0x0B, 0x22));
	const QRectF r = pictureRect();
	// Ask libobs for a picture of about the size shown.
	const qreal dpr = devicePixelRatioF();
	uint32_t gw = uint32_t(std::clamp(r.width() * dpr, 320.0, 1600.0)) & ~1u;
	m_grabW = gw;
	m_grabH = uint32_t(gw * double(m_H) / m_W) & ~1u;
	{
		QMutexLocker l(&m_imgLock);
		if (!m_image.isNull())
			p.drawImage(r, m_image);
		else
			p.fillRect(r, Qt::black);
	}
	// Picture edge and safe area (5 %), discreet.
	p.setPen(QPen(QColor(255, 255, 255, 40), 1));
	p.drawRect(r);
	p.setPen(QPen(QColor(255, 255, 255, 22), 1, Qt::DashLine));
	p.drawRect(r.adjusted(r.width() * 0.05, r.height() * 0.05, -r.width() * 0.05, -r.height() * 0.05));

	const auto list = items();
	if (list.isEmpty()) {
		p.setPen(QColor(255, 255, 255, 170));
		QFont f = font();
		f.setPointSizeF(f.pointSizeF() * 1.25);
		p.setFont(f);
		p.drawText(r, Qt::AlignCenter, T("Scène vide.\nGlissez ici une source de la liste, ou ajoutez une photo, une vidéo, un lien, un texte."));
	}
	// Faint outline of every element, so hidden or small ones can be found.
	for (obs_sceneitem_t *it : list) {
		if (it == m_selected || !obs_sceneitem_visible(it))
			continue;
		const Box b = boxOf(it);
		QPolygonF poly{toWidget(b.at(0, 0)), toWidget(b.at(1, 0)), toWidget(b.at(1, 1)), toWidget(b.at(0, 1))};
		p.setPen(QPen(QColor(255, 255, 255, 55), 1, Qt::DashLine));
		p.setBrush(Qt::NoBrush);
		p.drawPolygon(poly);
	}
	// Snapping guides.
	p.setPen(QPen(kGuide, 1.5));
	for (const QLineF &g : m_guides)
		p.drawLine(toWidget(g.p1()), toWidget(g.p2()));

	if (!m_selected || !list.contains(m_selected))
		return;
	const Box b = boxOf(m_selected);
	const bool locked = obs_sceneitem_locked(m_selected);
	QPolygonF poly{toWidget(b.at(0, 0)), toWidget(b.at(1, 0)), toWidget(b.at(1, 1)), toWidget(b.at(0, 1))};
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(0, 0, 0, 120), 3));
	p.drawPolygon(poly);
	p.setPen(QPen(locked ? QColor(255, 255, 255, 150) : kAccent, 2));
	p.drawPolygon(poly);
	if (locked)
		return;
	// Turn handle.
	const QPointF top = toWidget(b.at(0.5, 0));
	QPointF up = top - toWidget(b.center());
	const double len = std::hypot(up.x(), up.y());
	up = len > 0.1 ? up / len : QPointF(0, -1);
	const QPointF rot = top + up * kRotGap;
	p.setPen(QPen(kAccent, 2));
	p.drawLine(top, rot);
	p.setBrush(m_hover == 8 || m_drag == Rotate ? kGuide : QColor(Qt::white));
	p.drawEllipse(rot, kHandle + 1, kHandle + 1);
	// Turn arrow drawn inside the round handle.
	p.setPen(QPen(kAccent, 1.6));
	p.drawArc(QRectF(rot.x() - 4.5, rot.y() - 4.5, 9, 9), 40 * 16, 270 * 16);
	// Size handles.
	for (int h = 0; h < 8; ++h) {
		const QPointF uv = handleUV(h);
		const QPointF c = toWidget(b.at(uv.x(), uv.y()));
		p.setPen(QPen(kAccent, 2));
		p.setBrush(m_hover == h ? kGuide : QColor(Qt::white));
		if (h % 2 == 0)
			p.drawRect(QRectF(c.x() - kHandle, c.y() - kHandle, 2 * kHandle, 2 * kHandle));
		else
			p.drawRoundedRect(QRectF(c.x() - kHandle, c.y() - kHandle * 0.6, 2 * kHandle, 1.2 * kHandle), 3, 3);
	}
	// Size / angle label while dragging.
	if (m_drag != None) {
		vec2 bounds;
		obs_sceneitem_get_bounds(m_selected, &bounds);
		QString txt;
		if (m_drag == Rotate)
			txt = QString("%1°").arg(obs_sceneitem_get_rot(m_selected), 0, 'f', 0);
		else if (m_drag == Move) {
			vec2 pos;
			obs_sceneitem_get_pos(m_selected, &pos);
			txt = QString("x %1  y %2").arg(int(pos.x - bounds.x / 2)).arg(int(pos.y - bounds.y / 2));
		} else
			txt = QString("%1 × %2").arg(int(bounds.x)).arg(int(bounds.y));
		const QPointF at = toWidget(b.at(0.5, 1)) + QPointF(0, 22);
		QFont f = font();
		f.setBold(true);
		p.setFont(f);
		const QRectF tr = QFontMetricsF(f).boundingRect(txt).adjusted(-10, -5, 10, 5);
		QRectF pill(at.x() - tr.width() / 2, at.y() - tr.height() / 2, tr.width(), tr.height());
		p.setPen(Qt::NoPen);
		p.setBrush(kAccent);
		p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
		p.setPen(Qt::white);
		p.drawText(pill, Qt::AlignCenter, txt);
	}
}

// ---------------------------------------------------------------------------
// Mouse.

void SceneCanvas::beginEdit()
{
	if (m_editing)
		return;
	m_editing = true;
	m_before = m_studio->sceneState(m_shot);
}

void SceneCanvas::endEdit()
{
	if (!m_editing)
		return;
	m_editing = false;
	const QJsonArray after = m_studio->sceneState(m_shot);
	if (after != m_before) {
		m_undo.push_back(m_before);
		if (m_undo.size() > 100)
			m_undo.removeFirst();
		m_redo.clear();
		m_studio->sceneEdited(m_shot);
		emit edited();
	}
}

static int indexOf(const QVector<obs_sceneitem_t *> &list, obs_sceneitem_t *it)
{
	return it ? int(list.indexOf(it)) : -1;
}

// After an undo the items are rebuilt: keep the same element selected,
// found by its source, even when its place in the stack changed.
QString SceneCanvas::sourceName(obs_sceneitem_t *item)
{
	obs_source_t *src = frame::childOf(obs_sceneitem_get_source(item));
	return src ? QString::fromUtf8(obs_source_get_name(src)) : QString();
}

void SceneCanvas::reselect(const QString &name, int index)
{
	const auto list = items();
	for (obs_sceneitem_t *it : list)
		if (!name.isEmpty() && sourceName(it) == name) {
			select(it);
			return;
		}
	select(index >= 0 && index < list.size() ? list[index] : nullptr);
}

void SceneCanvas::undo()
{
	if (m_undo.isEmpty())
		return;
	const QString selName = m_selected ? sourceName(m_selected) : QString();
	const int sel = indexOf(items(), m_selected);
	m_redo.push_back(m_studio->sceneState(m_shot));
	m_studio->setSceneState(m_shot, m_undo.takeLast());
	reselect(selName, sel);
	emit edited();
}

void SceneCanvas::redo()
{
	if (m_redo.isEmpty())
		return;
	const QString selName = m_selected ? sourceName(m_selected) : QString();
	const int sel = indexOf(items(), m_selected);
	m_undo.push_back(m_studio->sceneState(m_shot));
	m_studio->setSceneState(m_shot, m_redo.takeLast());
	reselect(selName, sel);
	emit edited();
}

void SceneCanvas::mousePressEvent(QMouseEvent *e)
{
	setFocus();
	if (e->button() != Qt::LeftButton)
		return;
	const QPointF wp = e->position();
	const QPointF c = toCanvas(wp);
	int h = handleAt(wp);
	if (h < 0) {
		obs_sceneitem_t *it = itemAt(c);
		// Alt + click goes through to the element below the selected one.
		if (it && it == m_selected && (e->modifiers() & Qt::AltModifier)) {
			const auto list = items();
			for (int i = int(list.indexOf(it)) - 1; i >= 0; --i) {
				const Box b = boxOf(list[i]);
				if (obs_sceneitem_visible(list[i]) && inside(b.p0, b.ux, b.uy, c)) {
					it = list[i];
					break;
				}
			}
		}
		select(it);
		if (!it || obs_sceneitem_locked(it))
			return;
	}
	beginEdit();
	m_pressCanvas = c;
	vec2 pos, bounds;
	obs_sceneitem_get_pos(m_selected, &pos);
	obs_sceneitem_get_bounds(m_selected, &bounds);
	m_startPos = QPointF(pos.x, pos.y);
	m_startSize = QSizeF(bounds.x, bounds.y);
	m_startRot = obs_sceneitem_get_rot(m_selected);
	obs_sceneitem_get_crop(m_selected, &m_startCrop);
	m_handle = h;
	if (h == 8)
		m_drag = Rotate;
	else if (h >= 0) {
		m_drag = (e->modifiers() & Qt::AltModifier) && h % 2 == 1 ? Crop : Resize;
		const QPointF uv = handleUV(h);
		const Box b = boxOf(m_selected);
		m_anchor = b.at(1 - uv.x(), 1 - uv.y());
	} else
		m_drag = Move;
	update();
}

void SceneCanvas::mouseMoveEvent(QMouseEvent *e)
{
	const QPointF wp = e->position();
	if (m_drag == None) {
		updateCursor(wp, e->modifiers());
		update();
		return;
	}
	if (!m_selected)
		return;
	const QPointF c = toCanvas(wp);
	switch (m_drag) {
	case Move:
		applyMove(c, e->modifiers());
		break;
	case Resize:
		applyResize(c, e->modifiers());
		break;
	case Rotate:
		applyRotate(c, e->modifiers());
		break;
	case Crop:
		applyCrop(c);
		break;
	default:
		break;
	}
	update();
}

void SceneCanvas::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	m_drag = None;
	m_guides.clear();
	endEdit();
	updateCursor(e->position(), e->modifiers());
	update();
}

void SceneCanvas::mouseDoubleClickEvent(QMouseEvent *e)
{
	// Double click: the element fills the whole picture, again = back.
	obs_sceneitem_t *it = itemAt(toCanvas(e->position()));
	if (!it || obs_sceneitem_locked(it))
		return;
	select(it);
	beginEdit();
	vec2 b;
	obs_sceneitem_get_bounds(it, &b);
	const bool full = std::abs(b.x - float(m_W)) < 1 && std::abs(b.y - float(m_H)) < 1 &&
			  std::abs(obs_sceneitem_get_rot(it)) < 0.01f;
	if (full) {
		b = {m_W * 0.5f, m_H * 0.5f};
	} else {
		b = {float(m_W), float(m_H)};
		obs_sceneitem_set_rot(it, 0);
	}
	vec2 pos = {m_W / 2.0f, m_H / 2.0f};
	obs_sceneitem_set_bounds(it, &b);
	obs_sceneitem_set_pos(it, &pos);
	endEdit();
	update();
}

void SceneCanvas::applyMove(const QPointF &c, Qt::KeyboardModifiers mods)
{
	QPointF pos = m_startPos + (c - m_pressCanvas);
	m_guides.clear();
	if (!(mods & (Qt::ControlModifier | Qt::MetaModifier))) {
		// Snap the box's edges and centre to the picture's and to the other
		// elements' edges and centres.
		const double tol = kSnap * m_W / pictureRect().width();
		const Box b = boxOf(m_selected);
		const QPointF off = pos - QPointF(m_startPos.x(), m_startPos.y()) - (b.center() - m_startPos);
		Q_UNUSED(off);
		// Axis-aligned extent of the box around its centre.
		double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
		for (const QPointF &q : {b.at(0, 0), b.at(1, 0), b.at(1, 1), b.at(0, 1)}) {
			minX = std::min(minX, q.x() - b.center().x());
			maxX = std::max(maxX, q.x() - b.center().x());
			minY = std::min(minY, q.y() - b.center().y());
			maxY = std::max(maxY, q.y() - b.center().y());
		}
		QVector<double> xs{0, m_W / 2.0, double(m_W), m_W * 0.05, m_W * 0.95};
		QVector<double> ys{0, m_H / 2.0, double(m_H), m_H * 0.05, m_H * 0.95};
		for (obs_sceneitem_t *it : items()) {
			if (it == m_selected || !obs_sceneitem_visible(it))
				continue;
			const Box o = boxOf(it);
			double a = 1e9, z = -1e9, t = 1e9, u = -1e9;
			for (const QPointF &q : {o.at(0, 0), o.at(1, 0), o.at(1, 1), o.at(0, 1)}) {
				a = std::min(a, q.x());
				z = std::max(z, q.x());
				t = std::min(t, q.y());
				u = std::max(u, q.y());
			}
			xs << a << z << (a + z) / 2;
			ys << t << u << (t + u) / 2;
		}
		auto snapAxis = [&](double centre, double lo, double hi, const QVector<double> &lines, double *out,
				    double *line) {
			double best = tol;
			bool found = false;
			for (double l : lines)
				for (double edge : {centre + lo, centre, centre + hi}) {
					const double d = l - edge;
					if (std::abs(d) < best) {
						best = std::abs(d);
						*out = centre + d;
						*line = l;
						found = true;
					}
				}
			return found;
		};
		double nx, ny, lx, ly;
		if (snapAxis(pos.x(), minX, maxX, xs, &nx, &lx)) {
			pos.setX(nx);
			m_guides << QLineF(lx, 0, lx, m_H);
		}
		if (snapAxis(pos.y(), minY, maxY, ys, &ny, &ly)) {
			pos.setY(ny);
			m_guides << QLineF(0, ly, m_W, ly);
		}
	}
	vec2 v = {float(pos.x()), float(pos.y())};
	obs_sceneitem_set_pos(m_selected, &v);
}

void SceneCanvas::applyResize(const QPointF &c, Qt::KeyboardModifiers mods)
{
	const double r = m_startRot * M_PI / 180.0;
	const QPointF ux(std::cos(r), std::sin(r)), uy(-std::sin(r), std::cos(r));
	const QPointF uv = handleUV(m_handle);
	const int hx = uv.x() < 0.25 ? -1 : (uv.x() > 0.75 ? 1 : 0);
	const int hy = uv.y() < 0.25 ? -1 : (uv.y() > 0.75 ? 1 : 0);
	const QPointF d = c - m_anchor;
	double w = m_startSize.width(), h = m_startSize.height();
	if (hx)
		w = std::max(8.0, (d.x() * ux.x() + d.y() * ux.y()) * hx);
	if (hy)
		h = std::max(8.0, (d.x() * uy.x() + d.y() * uy.y()) * hy);
	// Corners keep the shape unless Shift is held.
	if (hx && hy && !(mods & Qt::ShiftModifier) && m_startSize.width() > 0 && m_startSize.height() > 0) {
		const double k = std::max(w / m_startSize.width(), h / m_startSize.height());
		w = m_startSize.width() * k;
		h = m_startSize.height() * k;
	}
	// Alt on a corner: size from the centre.
	QPointF centre;
	if ((mods & Qt::AltModifier) && hx && hy) {
		centre = m_startPos;
		const QPointF dc = c - m_startPos;
		const double k = std::max(std::abs(dc.x() * ux.x() + dc.y() * ux.y()) * 2 / std::max(1.0, m_startSize.width()),
					  std::abs(dc.x() * uy.x() + dc.y() * uy.y()) * 2 / std::max(1.0, m_startSize.height()));
		w = std::max(8.0, m_startSize.width() * k);
		h = std::max(8.0, m_startSize.height() * k);
	} else {
		centre = m_anchor + ux * (hx * w / 2) + uy * (hy * h / 2);
		if (!hx)
			centre = m_anchor + uy * (hy * h / 2) + (m_startPos - (m_anchor + uy * (hy * m_startSize.height() / 2)));
		if (!hy)
			centre = m_anchor + ux * (hx * w / 2) + (m_startPos - (m_anchor + ux * (hx * m_startSize.width() / 2)));
	}
	m_guides.clear();
	vec2 b = {float(w), float(h)}, pos = {float(centre.x()), float(centre.y())};
	obs_sceneitem_set_bounds(m_selected, &b);
	obs_sceneitem_set_pos(m_selected, &pos);
}

void SceneCanvas::applyRotate(const QPointF &c, Qt::KeyboardModifiers mods)
{
	const double a0 = std::atan2(m_pressCanvas.y() - m_startPos.y(), m_pressCanvas.x() - m_startPos.x());
	const double a1 = std::atan2(c.y() - m_startPos.y(), c.x() - m_startPos.x());
	double rot = m_startRot + (a1 - a0) * 180.0 / M_PI;
	rot = std::fmod(rot + 540.0, 360.0) - 180.0;
	if (mods & Qt::ShiftModifier)
		rot = std::round(rot / 15.0) * 15.0;
	else
		for (double s : {-180.0, -90.0, 0.0, 90.0, 180.0})
			if (std::abs(rot - s) < 3.0)
				rot = s;
	obs_sceneitem_set_rot(m_selected, float(rot));
}

void SceneCanvas::applyCrop(const QPointF &c)
{
	// Alt + a side: cut that side of the picture without making it smaller.
	obs_source_t *src = obs_sceneitem_get_source(m_selected);
	const double sw = obs_source_get_width(src), sh = obs_source_get_height(src);
	if (sw <= 0 || sh <= 0 || m_startSize.width() <= 0 || m_startSize.height() <= 0)
		return;
	const double r = m_startRot * M_PI / 180.0;
	const QPointF ux(std::cos(r), std::sin(r)), uy(-std::sin(r), std::cos(r));
	const QPointF uv = handleUV(m_handle);
	const int hx = uv.x() < 0.25 ? -1 : (uv.x() > 0.75 ? 1 : 0);
	const int hy = uv.y() < 0.25 ? -1 : (uv.y() > 0.75 ? 1 : 0);
	const QPointF d = c - m_pressCanvas;
	obs_sceneitem_crop crop = m_startCrop;
	const double visW = sw - m_startCrop.left - m_startCrop.right, visH = sh - m_startCrop.top - m_startCrop.bottom;
	double w = m_startSize.width(), h = m_startSize.height();
	if (hx) {
		const double move = (d.x() * ux.x() + d.y() * ux.y()) * hx; // >0 = outwards
		const double px = std::clamp(-move * visW / m_startSize.width(), -double(hx < 0 ? m_startCrop.left : m_startCrop.right),
					     visW - 16);
		if (hx < 0)
			crop.left = std::max(0, int(m_startCrop.left + px));
		else
			crop.right = std::max(0, int(m_startCrop.right + px));
		w = m_startSize.width() * (sw - crop.left - crop.right) / visW;
	}
	if (hy) {
		const double move = (d.x() * uy.x() + d.y() * uy.y()) * hy;
		const double px = std::clamp(-move * visH / m_startSize.height(), -double(hy < 0 ? m_startCrop.top : m_startCrop.bottom),
					     visH - 16);
		if (hy < 0)
			crop.top = std::max(0, int(m_startCrop.top + px));
		else
			crop.bottom = std::max(0, int(m_startCrop.bottom + px));
		h = m_startSize.height() * (sh - crop.top - crop.bottom) / visH;
	}
	QPointF c2 = m_startPos;
	if (hx)
		c2 = m_anchor + ux * (hx * w / 2) + (m_startPos - (m_anchor + ux * (hx * m_startSize.width() / 2)));
	else if (hy)
		c2 = m_anchor + uy * (hy * h / 2) + (m_startPos - (m_anchor + uy * (hy * m_startSize.height() / 2)));
	obs_sceneitem_set_crop(m_selected, &crop);
	vec2 b = {float(w), float(h)}, pos = {float(c2.x()), float(c2.y())};
	obs_sceneitem_set_bounds(m_selected, &b);
	obs_sceneitem_set_pos(m_selected, &pos);
}

void SceneCanvas::wheelEvent(QWheelEvent *e)
{
	if (!m_selected || obs_sceneitem_locked(m_selected)) {
		e->ignore();
		return;
	}
	const QPoint a = e->angleDelta();
	const double steps = (a.y() != 0 ? a.y() : a.x()) / 120.0;
	if (steps == 0)
		return;
	beginEdit();
	if (e->modifiers() & Qt::ShiftModifier) {
		obs_sceneitem_set_rot(m_selected, obs_sceneitem_get_rot(m_selected) + float(steps * 5));
	} else {
		vec2 b;
		obs_sceneitem_get_bounds(m_selected, &b);
		const float k = float(std::pow(1.06, steps));
		b.x = std::max(8.0f, b.x * k);
		b.y = std::max(8.0f, b.y * k);
		obs_sceneitem_set_bounds(m_selected, &b);
	}
	endEdit();
	update();
}

void SceneCanvas::nudge(double dx, double dy)
{
	if (!m_selected || obs_sceneitem_locked(m_selected))
		return;
	beginEdit();
	vec2 pos;
	obs_sceneitem_get_pos(m_selected, &pos);
	pos.x += float(dx);
	pos.y += float(dy);
	obs_sceneitem_set_pos(m_selected, &pos);
	endEdit();
	update();
}

void SceneCanvas::keyPressEvent(QKeyEvent *e)
{
	const double step = (e->modifiers() & Qt::ShiftModifier) ? 10 : 1;
	const bool cmd = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
	switch (e->key()) {
	case Qt::Key_Left:
		nudge(-step, 0);
		return;
	case Qt::Key_Right:
		nudge(step, 0);
		return;
	case Qt::Key_Up:
		nudge(0, -step);
		return;
	case Qt::Key_Down:
		nudge(0, step);
		return;
	case Qt::Key_Delete:
	case Qt::Key_Backspace:
		emit deleteWanted();
		return;
	case Qt::Key_Escape:
		select(nullptr);
		return;
	case Qt::Key_D:
		if (cmd) {
			emit duplicateWanted();
			return;
		}
		break;
	case Qt::Key_Z:
		if (cmd) {
			if (e->modifiers() & Qt::ShiftModifier)
				redo();
			else
				undo();
			return;
		}
		break;
	case Qt::Key_Y:
		if (cmd) {
			redo();
			return;
		}
		break;
	default:
		break;
	}
	QWidget::keyPressEvent(e);
}

void SceneCanvas::contextMenuEvent(QContextMenuEvent *e)
{
	obs_sceneitem_t *it = itemAt(toCanvas(e->pos()));
	if (it)
		select(it);
	emit contextMenuWanted(it, e->globalPos());
}

void SceneCanvas::dragEnterEvent(QDragEnterEvent *e)
{
	if (e->mimeData()->hasFormat("application/x-studiospace-source"))
		e->acceptProposedAction();
}

void SceneCanvas::dropEvent(QDropEvent *e)
{
	const QString name = QString::fromUtf8(e->mimeData()->data("application/x-studiospace-source"));
	if (name.isEmpty())
		return;
	e->acceptProposedAction();
	emit dropped(name, toCanvas(e->position()));
}

void SceneCanvas::leaveEvent(QEvent *)
{
	m_hover = -1;
	update();
}
