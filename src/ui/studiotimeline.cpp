#include "studiomontage.h"
#include "colorwheel.h"
#include "i18n.h"
#include "core/edit/editrender.h"
#include <QDragEnterEvent>
#include "safecursor.h"
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>

using namespace edit;

namespace {
QString tc(qint64 ms, double fps)
{
	ms = std::max<qint64>(0, ms);
	const qint64 s = ms / 1000;
	const int f = int((ms % 1000) * fps / 1000);
	return QString("%1:%2:%3").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0')).arg(f, 2, 10, QChar('0'));
}
} // namespace

// --- Background rendering --------------------------------------------------------------

ViewerWorker::ViewerWorker() : m_renderer(std::make_unique<Renderer>()) {}
ViewerWorker::~ViewerWorker() = default;

void ViewerWorker::request(const Project &p, qint64 ms, QSize size, int mode, const QString &clipId)
{
	{
		std::lock_guard<std::mutex> lock(m_mx);
		m_project = p;
		m_ms = ms;
		m_size = size;
		m_mode = mode;
		m_clip = clipId;
		m_pending = true;
		if (m_busy)
			return; // the running job picks it up when done
		m_busy = true;
	}
	QMetaObject::invokeMethod(this, [this] { work(); }, Qt::QueuedConnection);
}

void ViewerWorker::work()
{
	for (;;) {
		Project p;
		qint64 ms;
		QSize size;
		int mode;
		QString clip;
		{
			std::lock_guard<std::mutex> lock(m_mx);
			if (!m_pending) {
				m_busy = false;
				return;
			}
			p = m_project;
			ms = m_ms;
			size = m_size;
			mode = m_mode;
			clip = m_clip;
			m_pending = false;
		}
		QImage img;
		const Clip *c = clip.isEmpty() ? nullptr : p.clipById(clip);
		if (mode == 0 || !c || (c->kind != "media" && c->kind != "sequence")) {
			img = m_renderer->render(p, ms, size.width(), size.height());
		} else {
			const Media *m = p.mediaById(c->mediaId);
			QSize s = size;
			if (m && m->width > 0)
				s = QSize(m->width, m->height).scaled(size, Qt::KeepAspectRatio);
			const qint64 at = std::clamp(ms, c->start, c->end() - 1);
			if (mode == 2) {
				img = m_renderer->clipFrame(p, *c, at, s.width(), s.height(), false);
			} else if (mode == 3) {
				Clip shown = *c;
				const Window w = shown.window.at(at - c->start);
				shown.window = Window();
				img = m_renderer->clipFrame(p, shown, at, s.width(), s.height(), true);
				Renderer::applyWindow(img, w, true);
			} else if (mode == 5) { // qualifier: the picked colours only
				Clip shown = *c;
				const Qualifier q = shown.qualifier;
				shown.qualifier = Qualifier();
				img = m_renderer->clipFrame(p, shown, at, s.width(), s.height(), true);
				Renderer::applyQualifier(img, q, true);
			} else if (mode == 4) { // split: before | after
				QImage a = m_renderer->clipFrame(p, *c, at, s.width(), s.height(), false);
				QImage b = m_renderer->clipFrame(p, *c, at, s.width(), s.height(), true);
				if (!a.isNull() && !b.isNull()) {
					img = b;
					QPainter pa(&img);
					pa.drawImage(QRect(0, 0, img.width() / 2, img.height()), a, QRect(0, 0, img.width() / 2, img.height()));
					pa.setPen(QPen(Qt::white, 2));
					pa.drawLine(img.width() / 2, 0, img.width() / 2, img.height());
				}
			} else {
				img = m_renderer->clipFrame(p, *c, at, s.width(), s.height(), true);
			}
		}
		emit ready(img, ms);
	}
}

// --- Viewer ----------------------------------------------------------------------------

StudioViewer::StudioViewer(QWidget *parent) : QWidget(parent)
{
	setMinimumSize(320, 180);
	setMouseTracking(true);
}

void StudioViewer::setImage(const QImage &img)
{
	m_img = img;
	update();
}

QRectF StudioViewer::pictureRect() const
{
	const QSizeF s = QSizeF(m_img.isNull() ? m_canvas : m_img.size()).scaled(size(), Qt::KeepAspectRatio);
	return QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height());
}

void StudioViewer::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor("#03050f"));
	const QRectF r = pictureRect();
	if (m_img.isNull()) {
		p.fillRect(r, Qt::black);
		p.setPen(QColor(255, 255, 255, 120));
		p.drawText(r, Qt::AlignCenter, T("Importe des vidéos dans « Médias », puis glisse-les sur la timeline."));
		return;
	}
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(r, m_img);
	if (m_window && m_window->active()) {
		p.setRenderHint(QPainter::Antialiasing);
		const QPointF c(r.left() + m_window->cx * r.width(), r.top() + m_window->cy * r.height());
		p.save();
		p.translate(c);
		p.rotate(m_window->angle);
		p.setPen(QPen(QColor("#FFD60A"), 1.5, Qt::DashLine));
		p.setBrush(Qt::NoBrush);
		const double hw = m_window->w * r.width() / 2, hh = m_window->h * r.height() / 2;
		if (m_window->shape == "ellipse")
			p.drawEllipse(QPointF(0, 0), hw, hh);
		else if (m_window->shape == "rectangle")
			p.drawRect(QRectF(-hw, -hh, hw * 2, hh * 2));
		else
			p.drawLine(QPointF(-r.width(), 0), QPointF(r.width(), 0));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor("#FFD60A"));
		p.drawEllipse(QPointF(0, 0), 6, 6);
		if (m_window->shape != "degrade")
			p.drawRect(QRectF(hw - 5, hh - 5, 10, 10));
		p.restore();
	}
}

void StudioViewer::mousePressEvent(QMouseEvent *e)
{
	if (m_picking) {
		const QRectF r = pictureRect();
		if (r.contains(e->position()))
			emit picked(QPointF((e->position().x() - r.left()) / r.width(), (e->position().y() - r.top()) / r.height()));
		return;
	}
	if (!m_window || !m_window->active())
		return;
	const QRectF r = pictureRect();
	const QPointF c(r.left() + m_window->cx * r.width(), r.top() + m_window->cy * r.height());
	const double a = qDegreesToRadians(m_window->angle);
	const QPointF corner = c + QPointF(m_window->w * r.width() / 2 * std::cos(a) - m_window->h * r.height() / 2 * std::sin(a),
					   m_window->w * r.width() / 2 * std::sin(a) + m_window->h * r.height() / 2 * std::cos(a));
	if (m_window->shape != "degrade" && QLineF(e->position(), corner).length() < 14)
		m_drag = 2;
	else
		m_drag = 1;
	m_grab = e->position() - c;
}

void StudioViewer::mouseMoveEvent(QMouseEvent *e)
{
	if (!m_drag || !m_window)
		return;
	const QRectF r = pictureRect();
	if (m_drag == 1) {
		const QPointF c = e->position() - m_grab;
		m_window->cx = std::clamp((c.x() - r.left()) / r.width(), -0.2, 1.2);
		m_window->cy = std::clamp((c.y() - r.top()) / r.height(), -0.2, 1.2);
	} else {
		const QPointF c(r.left() + m_window->cx * r.width(), r.top() + m_window->cy * r.height());
		const QPointF d = e->position() - c;
		const double a = qDegreesToRadians(m_window->angle);
		const double lx = d.x() * std::cos(a) + d.y() * std::sin(a), ly = -d.x() * std::sin(a) + d.y() * std::cos(a);
		m_window->w = std::clamp(std::abs(lx) * 2 / r.width(), 0.03, 2.0);
		m_window->h = std::clamp(std::abs(ly) * 2 / r.height(), 0.03, 2.0);
	}
	update();
	emit windowMoved();
}

void StudioViewer::mouseReleaseEvent(QMouseEvent *)
{
	m_drag = 0;
}

void StudioViewer::wheelEvent(QWheelEvent *e)
{
	const int d = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
	if (d)
		emit wheelTime(d > 0 ? -1 : 1);
}

// --- Timeline --------------------------------------------------------------------------

StudioTimeline::StudioTimeline(StudioMontage *owner, QWidget *parent) : QWidget(parent), m_o(owner)
{
	setAcceptDrops(true);
	setMouseTracking(true);
	setMinimumHeight(90); // the page gives it what is left; tracks scroll when it is short
	setFocusPolicy(Qt::ClickFocus);
}

QVector<int> StudioTimeline::trackOrder() const
{
	// V3, V2, V1 from the top, then A1, A2, A3 (as many as the project has).
	const Project &pr = m_o->project();
	QVector<int> order;
	for (int t = pr.videoTracks - 1; t >= 0; --t)
		order << t;
	for (int t = 0; t < pr.audioTracks; ++t)
		order << kA1 + t;
	return order;
}

double StudioTimeline::trackHeight(int track) const
{
	const Project &pr = m_o->project();
	const double avail = std::max(120.0, height() - kRuler - 8);
	// Room shared like before (60 % pictures, 40 % sound), never thinner than 24 px.
	return isVideoTrack(track) ? std::max(24.0, avail * 0.6 / std::max(3, pr.videoTracks))
				   : std::max(22.0, avail * 0.4 / std::max(3, pr.audioTracks));
}

double StudioTimeline::contentHeight() const
{
	double h = 8;
	for (int t : trackOrder())
		h += trackHeight(t);
	return h;
}

double StudioTimeline::yOfTrack(int track) const
{
	double y = kRuler + 2 - m_vscroll;
	for (int t : trackOrder()) {
		if (t == track)
			return y + (isAudioTrack(t) ? 6 : 0);
		y += trackHeight(t);
	}
	return y;
}

int StudioTimeline::trackAtY(double y) const
{
	if (y < kRuler)
		return -1;
	for (int t : trackOrder())
		if (y >= yOfTrack(t) && y < yOfTrack(t) + trackHeight(t))
			return t;
	return -1;
}

double StudioTimeline::xAt(qint64 ms) const
{
	return kHead + (ms - m_scroll) * m_pxPerMs;
}

qint64 StudioTimeline::msAt(double x) const
{
	return std::max<qint64>(0, m_scroll + qint64((x - kHead) / m_pxPerMs));
}

void StudioTimeline::zoomBy(double f)
{
	const qint64 anchor = m_o->playhead();
	const double ax = xAt(anchor);
	m_pxPerMs = std::clamp(m_pxPerMs * f, 0.002, 1.5);
	m_scroll = std::max<qint64>(0, anchor - qint64((ax - kHead) / m_pxPerMs));
	update();
}

void StudioTimeline::ensureVisible(qint64 ms)
{
	const double x = xAt(ms);
	if (x < kHead || x > width() - 20) {
		m_scroll = std::max<qint64>(0, ms - qint64((width() - kHead) * 0.25 / m_pxPerMs));
		update();
	}
}

qint64 StudioTimeline::snap(qint64 ms, const QString &ignoreLink) const
{
	if (!m_magnet)
		return ms;
	const double tol = 8 / m_pxPerMs;
	qint64 best = ms;
	double bestD = tol;
	auto consider = [&](qint64 v) {
		const double d = std::abs(double(v - ms));
		if (d < bestD) {
			bestD = d;
			best = v;
		}
	};
	consider(0);
	consider(m_o->playhead());
	for (const Repere &r : m_o->project().reperes)
		consider(r.ms);
	if (m_o->markIn() >= 0)
		consider(m_o->markIn());
	if (m_o->markOut() >= 0)
		consider(m_o->markOut());
	for (const Clip &c : m_o->project().clips) {
		if (!ignoreLink.isEmpty() && (c.id == ignoreLink || c.link == ignoreLink))
			continue;
		consider(c.start);
		consider(c.end());
	}
	return best;
}

int StudioTimeline::clipAt(QPointF pos, int *edge) const
{
	const int t = trackAtY(pos.y());
	if (t < 0)
		return -1;
	const auto &clips = m_o->project().clips;
	for (int i = clips.size() - 1; i >= 0; --i) {
		const Clip &c = clips[i];
		if (c.track != t)
			continue;
		const double x0 = xAt(c.start), x1 = xAt(c.end());
		if (pos.x() >= x0 - 4 && pos.x() <= x1 + 4) {
			if (edge)
				*edge = pos.x() < x0 + 7 ? -1 : pos.x() > x1 - 7 ? 1 : 0;
			return i;
		}
	}
	return -1;
}

void StudioTimeline::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.fillRect(rect(), QColor("#060a1f"));
	const Project &pr = m_o->project();
	// Ruler.
	p.fillRect(QRectF(0, 0, width(), kRuler), QColor("#0b1233"));
	const double secPx = m_pxPerMs * 1000;
	int stepS = 1;
	for (int s : {1, 2, 5, 10, 15, 30, 60, 120, 300, 600})
		if (s * secPx >= 70) {
			stepS = s;
			break;
		}
	p.setFont(QFont("DM Sans", 8));
	for (qint64 s = (m_scroll / 1000 / stepS) * stepS;; s += stepS) {
		const double x = xAt(s * 1000);
		if (x > width())
			break;
		if (x < kHead)
			continue;
		p.setPen(QColor(126, 166, 255, 120));
		p.drawLine(QPointF(x, kRuler - 8), QPointF(x, kRuler));
		p.setPen(QColor("#8A95C9"));
		p.drawText(QPointF(x + 3, 14), tc(s * 1000, pr.fps).left(5));
	}
	// Markers of the live: ★ moment (gold), ✂ cut (red, the passage between two ✂ shaded), chapter (blue).
	{
		QVector<qint64> cuts;
		for (const Repere &r : pr.reperes)
			if (r.kind == "couper")
				cuts << r.ms;
		std::sort(cuts.begin(), cuts.end());
		for (int i = 0; i + 1 < cuts.size(); i += 2) {
			const double x0 = std::max<double>(kHead, xAt(cuts[i])), x1 = xAt(cuts[i + 1]);
			if (x1 > kHead && x0 < width())
				p.fillRect(QRectF(x0, kRuler, x1 - x0, height() - kRuler), QColor(255, 61, 87, 34));
		}
		p.setFont(QFont("DM Sans", 8, QFont::DemiBold));
		for (const Repere &r : pr.reperes) {
			const double x = xAt(r.ms);
			if (x < kHead || x > width())
				continue;
			const QColor col = r.kind == "moment" ? QColor("#FFC24B") : r.kind == "couper" ? QColor("#FF3D57")
												 : QColor("#7EA6FF");
			p.setPen(QPen(col, 1, Qt::DashLine));
			p.drawLine(QPointF(x, kRuler), QPointF(x, height()));
			QPainterPath flag;
			flag.moveTo(x, 2);
			flag.lineTo(x + 9, 2);
			flag.lineTo(x + 9, 12);
			flag.lineTo(x, 16);
			flag.closeSubpath();
			p.fillPath(flag, col);
			const QString label = r.kind == "moment" ? QStringLiteral("★") : r.kind == "couper" ? QStringLiteral("✂")
													  : r.title;
			if (!label.isEmpty()) {
				p.setPen(col);
				p.drawText(QPointF(x + 12, kRuler - 4), label.left(28));
			}
		}
	}
	// Tracks (they scroll under the ruler when there are many).
	if (!m_vscrollUser) {
		// Until the user scrolls, V1 and A1 (where most of the work is) stay in view.
		const double v1Bottom = yOfTrack(0) + m_vscroll + trackHeight(0);
		const double a1Bottom = yOfTrack(kA1) + m_vscroll + trackHeight(kA1);
		m_vscroll = std::max(0.0, std::min(v1Bottom - kRuler - 10, a1Bottom - height() + 4));
	}
	m_vscroll = std::clamp(m_vscroll, 0.0, std::max(0.0, contentHeight() - (height() - kRuler)));
	p.save();
	p.setClipRect(QRectF(0, kRuler, width(), height() - kRuler));
	for (int t : trackOrder()) {
		const double y = yOfTrack(t), h = trackHeight(t);
		p.fillRect(QRectF(kHead, y, width() - kHead, h - 2), t % 2 ? QColor("#0a1030") : QColor("#0c1338"));
		p.fillRect(QRectF(0, y, kHead - 2, h - 2), QColor("#111a45"));
		p.setPen(isVideoTrack(t) ? QColor("#7EA6FF") : QColor("#22C55E"));
		p.setFont(QFont("Sora", 10, QFont::DemiBold));
		p.drawText(QRectF(0, y, kHead - 2, h - 2), Qt::AlignCenter,
			   trackName(t));
	}
	// Clips.
	p.setFont(QFont("DM Sans", 8, QFont::DemiBold));
	for (const Clip &c : pr.clips) {
		const double y = yOfTrack(c.track) + 2, h = trackHeight(c.track) - 6;
		double x0 = xAt(c.start), x1 = xAt(c.end());
		if (x1 < kHead || x0 > width())
			continue;
		x0 = std::max(x0, kHead);
		const QRectF r(x0, y, std::max(2.0, x1 - x0), h);
		QColor a, b;
		if (isAudioTrack(c.track))
			a = QColor("#14532d"), b = QColor("#1f7a45");
		else if (c.kind == "titre")
			a = QColor("#4c1d95"), b = QColor("#7c3aed");
		else if (c.kind == "intro")
			a = QColor("#7a4b00"), b = QColor("#d48a00");
		else if (c.kind == "couleur")
			a = QColor("#334155"), b = QColor("#64748b");
		else if (c.kind == "sequence")
			a = QColor("#0b5c63"), b = QColor("#14a3a8");
		else
			a = QColor("#0f2f8a"), b = QColor("#1A5BFF");
		QLinearGradient g(r.topLeft(), r.bottomLeft());
		g.setColorAt(0, b);
		g.setColorAt(1, a);
		QPainterPath path;
		path.addRoundedRect(r, 5, 5);
		p.fillPath(path, g);
		// Thumbnail at the head of video clips.
		if (isVideoTrack(c.track) && c.kind == "media" && r.width() > 50) {
			const QImage th = m_o->thumbnail(c.mediaId);
			if (!th.isNull()) {
				const double tw = std::min(r.width() * 0.5, h * th.width() / std::max(1, th.height()));
				p.save();
				p.setClipPath(path);
				p.drawImage(QRectF(r.left(), r.top(), tw, h), th);
				p.restore();
			}
		}
		// Sound: a light wave pattern (indicative).
		if (isAudioTrack(c.track) && r.width() > 10) {
			p.setPen(QPen(QColor(255, 255, 255, c.muted ? 30 : 90), 1));
			const double mid = r.center().y();
			for (double x = r.left() + 2; x < r.right() - 2; x += 3) {
				const double v = (0.35 + 0.65 * std::abs(std::sin(x * 0.37) * std::cos(x * 0.071))) * h * 0.38 * std::min(1.0, c.volume);
				p.drawLine(QPointF(x, mid - v), QPointF(x, mid + v));
			}
			// Fades.
			p.setPen(QPen(QColor("#FFD60A"), 1.2));
			if (c.fadeIn > 0)
				p.drawLine(QPointF(xAt(c.start), r.bottom()), QPointF(xAt(c.start + c.fadeIn), r.top()));
			if (c.fadeOut > 0)
				p.drawLine(QPointF(xAt(c.end() - c.fadeOut), r.top()), QPointF(xAt(c.end()), r.bottom()));
		}
		// Label.
		QString label;
		if (c.kind == "sequence") {
			label = QStringLiteral("⧉ ") + pr.timelineNameOf(c.sequence);
		} else if (c.kind == "media" && c.multicam) {
			label = QStringLiteral("▣ ") + (c.mediaId == pr.programMedia ? T("Programme") : pr.angleName(c.mediaId));
		} else if (c.kind == "media") {
			const Media *m = pr.mediaById(c.mediaId);
			label = m ? m->name() : QString();
		} else {
			label = c.text.isEmpty() ? T(c.kind == "intro" ? "Intro" : c.kind == "titre" ? "Titre" : "Couleur") : c.text;
		}
		if (std::abs(c.speed - 1) > 0.001)
			label += QString("  %1%").arg(int(std::lround(c.speed * 100)));
		if (c.reverse)
			label += QStringLiteral("  ◀");
		if (!c.grade.isNeutral())
			label += QStringLiteral("  ●");
		p.setPen(Qt::white);
		p.drawText(r.adjusted(isVideoTrack(c.track) && c.kind == "media" ? std::min(r.width() * 0.5, h * 1.78) + 4 : 6, 2, -4, -2),
			   Qt::AlignLeft | Qt::AlignTop, p.fontMetrics().elidedText(label, Qt::ElideRight, int(r.width() - 10)));
		// Transition marker over the cut.
		if (!c.transition.isEmpty() && c.transitionMs > 0) {
			const double tx0 = xAt(c.start - c.transitionMs / 2), tx1 = xAt(c.start + c.transitionMs / 2);
			const QRectF tr(tx0, y + h * 0.55, std::max(8.0, tx1 - tx0), h * 0.42);
			QPainterPath tp;
			tp.addRoundedRect(tr, 3, 3);
			p.fillPath(tp, QColor(255, 255, 255, 200));
			p.setPen(QPen(QColor("#1A5BFF"), 1.2));
			p.drawLine(tr.bottomLeft(), tr.topRight());
		}
		// Key frames: diamonds at the bottom of the clip; on sound, the
		// volume line between them (as in DaVinci and Fairlight).
		if (!c.keys.isEmpty() && r.width() > 6) {
			p.save();
			p.setClipPath(path);
			if (isAudioTrack(c.track)) {
				QPainterPath vl;
				bool first = true;
				const double step = std::max(2.0, r.width() / 200);
				for (double x = r.left(); x <= r.right(); x += step) {
					const double local = (x - xAt(c.start)) / std::max(1e-9, xAt(c.start + 1000) - xAt(c.start)) * 1000;
					const double vy = r.bottom() - 3 - std::clamp(c.volumeAt(local) / 2.0, 0.0, 1.0) * (h - 6);
					if (first)
						vl.moveTo(x, vy), first = false;
					else
						vl.lineTo(x, vy);
				}
				p.setPen(QPen(QColor("#FFD60A"), 1.4));
				p.setBrush(Qt::NoBrush);
				p.drawPath(vl);
			}
			for (const Keyframe &k : c.keys) {
				if (isAudioTrack(c.track) && k.volume < 0)
					continue;
				const double kx = xAt(c.start + k.t);
				const double ky = isAudioTrack(c.track) ? r.bottom() - 3 - std::clamp(k.volume / 2.0, 0.0, 1.0) * (h - 6) : r.bottom() - 7;
				QPainterPath d;
				d.moveTo(kx, ky - 5);
				d.lineTo(kx + 5, ky);
				d.lineTo(kx, ky + 5);
				d.lineTo(kx - 5, ky);
				d.closeSubpath();
				p.fillPath(d, QColor("#FFD60A"));
				p.setPen(QPen(QColor("#0D1846"), 1));
				p.drawPath(d);
			}
			p.restore();
		}
		if (c.id == m_o->selected()) {
			p.setPen(QPen(QColor("#FFD60A"), 2));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 5, 5);
		}
	}
	p.restore();
	// Drop indicator.
	if (m_dropTrack >= 0 && m_dropMs >= 0) {
		const double x = xAt(m_dropMs);
		p.fillRect(QRectF(x - 1, yOfTrack(m_dropTrack), 3, trackHeight(m_dropTrack)), QColor("#FFD60A"));
	}
	// In / Out marks (three-point editing): a light band on the ruler.
	if (m_o->markIn() >= 0 || m_o->markOut() >= 0) {
		const qint64 a = m_o->markIn() >= 0 ? m_o->markIn() : 0;
		const qint64 b = m_o->markOut() >= 0 ? m_o->markOut() : std::max(a, m_o->project().duration());
		const double xa = std::max(kHead, xAt(a)), xb = xAt(b);
		if (xb > xa)
			p.fillRect(QRectF(xa, 0, xb - xa, kRuler), QColor(255, 214, 10, 60));
		p.setPen(QPen(QColor("#FFD60A"), 2));
		if (m_o->markIn() >= 0 && xAt(a) >= kHead)
			p.drawLine(QPointF(xAt(a), 0), QPointF(xAt(a), kRuler));
		if (m_o->markOut() >= 0 && xb >= kHead)
			p.drawLine(QPointF(xb, 0), QPointF(xb, kRuler));
	}
	// Playhead.
	const double px = xAt(m_o->playhead());
	if (px >= kHead) {
		p.setPen(QPen(QColor("#FF3D57"), 1.5));
		p.drawLine(QPointF(px, 0), QPointF(px, height()));
		QPainterPath head;
		head.moveTo(px - 6, 0);
		head.lineTo(px + 6, 0);
		head.lineTo(px, 9);
		head.closeSubpath();
		p.fillPath(head, QColor("#FF3D57"));
	}
}

void StudioTimeline::mousePressEvent(QMouseEvent *e)
{
	const QPointF pos = e->position();
	m_dragMode = 0;
	if (pos.y() < kRuler || pos.x() < kHead) {
		m_dragMode = 1;
		m_o->setPlayhead(msAt(pos.x()));
		return;
	}
	int edge = 0;
	const int i = clipAt(pos, &edge);
	if (i < 0) {
		m_o->select(QString());
		m_dragMode = 1;
		m_o->setPlayhead(msAt(pos.x()));
		return;
	}
	const Clip c = m_o->project().clips[i];
	if (m_blade) {
		m_o->snapshot();
		m_o->project().split(c.id, snap(msAt(pos.x()), QString()));
		m_o->changed();
		return;
	}
	m_o->select(c.id);
	m_before = m_o->project();
	m_dragClip = c.id;
	m_dragMode = edge < 0 ? 3 : edge > 0 ? 4 : 2;
	m_dragOffset = msAt(pos.x()) - c.start;
	m_pressMs = msAt(pos.x());
	if (m_trim) {
		const bool alt = e->modifiers() & Qt::AltModifier;
		if (edge != 0 && alt) {
			// Roll the cut: always handled from the clip after the cut.
			m_dragMode = 5;
			if (edge > 0) {
				const int n = m_o->project().nextOnTrack(i);
				if (n < 0)
					m_dragMode = 7;
				else
					m_dragClip = m_o->project().clips[n].id;
			} else if (m_o->project().previousOnTrack(i) < 0) {
				m_dragMode = 6;
			}
		} else if (edge != 0) {
			m_dragMode = edge < 0 ? 6 : 7;
		} else {
			m_dragMode = alt ? 9 : 8;
		}
	}
}

void StudioTimeline::mouseMoveEvent(QMouseEvent *e)
{
	const QPointF pos = e->position();
	if (!(e->buttons() & Qt::LeftButton)) {
		int edge = 0;
		const int i = m_blade ? -1 : clipAt(pos, &edge);
		setCursor(safeCursor(m_blade ? Qt::IBeamCursor
				  : (i >= 0 && edge != 0) ? (m_trim ? Qt::SplitHCursor : Qt::SizeHorCursor)
				  : (m_trim && i >= 0) ? Qt::SizeAllCursor : Qt::ArrowCursor));
		return;
	}
	if (m_dragMode == 1) {
		m_o->setPlayhead(msAt(pos.x()));
		return;
	}
	if (m_dragMode < 2)
		return;
	Project &pr = m_o->project();
	pr = m_before;
	Clip *c = pr.clipById(m_dragClip);
	if (!c)
		return;
	const QString link = c->link.isEmpty() ? c->id : c->link;
	if (m_dragMode >= 5) {
		const qint64 at = snap(msAt(pos.x()), link);
		const qint64 d = msAt(pos.x()) - m_pressMs;
		if (m_dragMode == 5)
			pr.roll(m_dragClip, at);
		else if (m_dragMode == 6)
			pr.ripple(m_dragClip, true, at);
		else if (m_dragMode == 7)
			pr.ripple(m_dragClip, false, at);
		else if (m_dragMode == 8)
			pr.slip(m_dragClip, -qint64(d * c->speed)); // drag right: earlier part of the media
		else
			pr.slide(m_dragClip, d);
		if (m_dragMode == 8)
			if (const Clip *k = pr.clipById(m_dragClip))
				m_o->setPlayhead(k->start); // shows the new first frame
		m_o->changed(false);
		update();
		return;
	}
	if (m_dragMode == 2) {
		qint64 ns = std::max<qint64>(0, msAt(pos.x()) - m_dragOffset);
		const qint64 len = c->length();
		const qint64 s1 = snap(ns, link), s2 = snap(ns + len, link) - len;
		ns = std::abs(s1 - ns) <= std::abs(s2 - ns) ? s1 : s2;
		const qint64 delta = ns - c->start;
		// Track change (same kind only); the linked clip keeps its own track.
		const int t = trackAtY(pos.y());
		if (t >= 0 && isVideoTrack(t) == isVideoTrack(c->track))
			c->track = t;
		for (Clip &o : pr.clips)
			if (o.id == m_dragClip || (!c->link.isEmpty() && o.link == c->link))
				o.start = std::max<qint64>(0, o.start + delta);
	} else {
		const qint64 at = snap(msAt(pos.x()), link);
		for (Clip &o : pr.clips) {
			if (!(o.id == m_dragClip || (!c->link.isEmpty() && o.link == c->link)))
				continue;
			const Media *m = pr.mediaById(o.mediaId);
			const qint64 maxSrc = (m && m->kind != Media::Image) ? m->durationMs : (1LL << 40);
			if (m_dragMode == 3) { // trim the head
				const qint64 delta = std::clamp<qint64>(at - o.start, -qint64(o.in / o.speed), o.length() - 100);
				const qint64 dsrc = qint64(delta * o.speed);
				if (o.reverse)
					o.out = std::clamp<qint64>(o.out - dsrc, o.in + 100, maxSrc);
				else
					o.in = std::clamp<qint64>(o.in + dsrc, 0, o.out - 100);
				o.start += delta;
			} else { // trim the tail
				const qint64 newLen = std::max<qint64>(100, at - o.start);
				const qint64 src = qint64(newLen * o.speed);
				if (o.reverse)
					o.in = std::clamp<qint64>(o.out - src, 0, o.out - 100);
				else
					o.out = std::clamp<qint64>(o.in + src, o.in + 100, maxSrc);
			}
		}
	}
	m_o->changed(false);
	update();
}

void StudioTimeline::mouseReleaseEvent(QMouseEvent *)
{
	if (m_dragMode >= 2) {
		Project after = m_o->project();
		m_o->project() = m_before;
		if (after.toJson() != m_before.toJson()) {
			m_o->snapshot();
			m_o->project() = after;
		}
		m_o->changed();
	}
	m_dragMode = 0;
}

void StudioTimeline::mouseDoubleClickEvent(QMouseEvent *e)
{
	const int i = clipAt(e->position());
	if (i >= 0 && m_o->project().clips[i].kind == "sequence") {
		m_o->openTimeline(m_o->project().clips[i].sequence); // inside the nested timeline
		return;
	}
	if (i >= 0)
		m_o->setPlayhead(m_o->project().clips[i].start);
}

void StudioTimeline::wheelEvent(QWheelEvent *e)
{
	const int d = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
	if (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
		zoomBy(d > 0 ? 1.25 : 0.8);
		return;
	}
	// Over the track names, or with Shift: up and down through the tracks.
	if ((e->position().x() < kHead || (e->modifiers() & Qt::ShiftModifier)) && contentHeight() > height() - kRuler) {
		m_vscroll = std::clamp(m_vscroll - d * 0.5, 0.0, contentHeight() - (height() - kRuler));
		m_vscrollUser = true;
		update();
		return;
	}
	m_scroll = std::max<qint64>(0, m_scroll - qint64(d / m_pxPerMs * 0.6));
	update();
}

void StudioTimeline::dragEnterEvent(QDragEnterEvent *e)
{
	if (e->mimeData()->hasUrls() || e->mimeData()->hasFormat("application/x-studiospace-media"))
		e->acceptProposedAction();
}

void StudioTimeline::dragMoveEvent(QDragMoveEvent *e)
{
	m_dropTrack = trackAtY(e->position().y());
	m_dropMs = snap(msAt(e->position().x()), QString());
	update();
	e->acceptProposedAction();
}

void StudioTimeline::dropEvent(QDropEvent *e)
{
	const int track = std::max(0, trackAtY(e->position().y()));
	const qint64 at = snap(msAt(e->position().x()), QString());
	m_dropTrack = -1;
	m_dropMs = -1;
	if (e->mimeData()->hasFormat("application/x-studiospace-media")) {
		const QString id = QString::fromUtf8(e->mimeData()->data("application/x-studiospace-media"));
		m_o->snapshot();
		const QString clip = m_o->project().addToTimeline(id, track, at);
		m_o->select(clip);
		m_o->changed();
	} else {
		QStringList files;
		for (const QUrl &u : e->mimeData()->urls())
			if (u.isLocalFile())
				files << u.toLocalFile();
		m_o->importFiles(files, track, at);
	}
	e->acceptProposedAction();
}
