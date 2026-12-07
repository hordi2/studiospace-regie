#include "colorwheel.h"
#include <QConicalGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kTint = 0.15, kMaster = 0.2;
}

ColorWheel::ColorWheel(const QString &title, QWidget *parent) : QWidget(parent), m_title(title)
{
	setMinimumSize(96, 160);
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	setFixedHeight(170);
	setCursor(Qt::CrossCursor);
}

QRectF ColorWheel::wheelRect() const
{
	const double s = std::min(width() - 10.0, height() - 56.0);
	return QRectF((width() - s) / 2, 20, s, s);
}

QRectF ColorWheel::barRect() const
{
	const QRectF w = wheelRect();
	return QRectF(w.left(), w.bottom() + 12, w.width(), 10);
}

void ColorWheel::setRgb(const double *rgb)
{
	const double master = (rgb[0] + rgb[1] + rgb[2]) / 3;
	const double r = rgb[0] - master, g = rgb[1] - master, b = rgb[2] - master;
	// Inverse of r = cos(a), g = cos(a-120°), b = cos(a+120°) (times magnitude).
	const double x = r - 0.5 * (g + b), y = (std::sqrt(3.0) / 2) * (g - b);
	const double mag = std::hypot(x, y) / 1.5 / kTint;
	const double a = std::atan2(y, x);
	m_x = std::cos(a) * std::min(1.0, mag);
	m_y = -std::sin(a) * std::min(1.0, mag);
	m_master = std::clamp(master / kMaster, -1.0, 1.0);
	update();
}

void ColorWheel::rgb(double *out) const
{
	const double mag = std::min(1.0, std::hypot(m_x, m_y)) * kTint;
	const double a = std::atan2(-m_y, m_x);
	out[0] = mag * std::cos(a) + m_master * kMaster;
	out[1] = mag * std::cos(a - 2 * M_PI / 3) + m_master * kMaster;
	out[2] = mag * std::cos(a + 2 * M_PI / 3) + m_master * kMaster;
}

void ColorWheel::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QColor("#8A95C9"));
	p.setFont(QFont("DM Sans", 9, QFont::DemiBold));
	p.drawText(QRectF(0, 0, width(), 18), Qt::AlignCenter, m_title);
	const QRectF r = wheelRect();
	// Hue ring: red at 0° (right), green at 120°, blue at 240°, as in the maths above.
	QConicalGradient hue(r.center(), 0);
	for (int i = 0; i <= 12; ++i)
		hue.setColorAt(i / 12.0, QColor::fromHsvF(std::fmod(i / 12.0, 1.0), 0.75, 0.9));
	p.setPen(Qt::NoPen);
	p.setBrush(hue);
	p.drawEllipse(r);
	QRadialGradient fade(r.center(), r.width() / 2);
	fade.setColorAt(0, QColor(30, 34, 60, 255));
	fade.setColorAt(0.85, QColor(30, 34, 60, 120));
	fade.setColorAt(1, QColor(30, 34, 60, 0));
	p.setBrush(fade);
	p.drawEllipse(r.adjusted(3, 3, -3, -3));
	p.setPen(QPen(QColor(255, 255, 255, 50), 1));
	p.drawLine(QPointF(r.center().x(), r.top() + 8), QPointF(r.center().x(), r.bottom() - 8));
	p.drawLine(QPointF(r.left() + 8, r.center().y()), QPointF(r.right() - 8, r.center().y()));
	const QPointF dot(r.center().x() + m_x * r.width() / 2 * 0.9, r.center().y() + m_y * r.height() / 2 * 0.9);
	p.setPen(QPen(Qt::white, 2));
	p.setBrush(QColor(0, 0, 0, 120));
	p.drawEllipse(dot, 6, 6);
	// Master bar.
	const QRectF b = barRect();
	QLinearGradient g(b.topLeft(), b.topRight());
	g.setColorAt(0, QColor(20, 20, 20));
	g.setColorAt(1, QColor(235, 235, 235));
	p.setPen(Qt::NoPen);
	p.setBrush(g);
	p.drawRoundedRect(b, 5, 5);
	const double mx = b.left() + (m_master + 1) / 2 * b.width();
	p.setPen(QPen(QColor("#1A5BFF"), 2));
	p.setBrush(Qt::white);
	p.drawEllipse(QPointF(mx, b.center().y()), 7, 7);
	// The three offsets, each in its colour (fits narrow wheels).
	double v[3];
	rgb(v);
	p.setFont(QFont("DM Sans", 8));
	const QColor cols[3] = {QColor("#FF7A7A"), QColor("#7AE08A"), QColor("#7EA6FF")};
	for (int i = 0; i < 3; ++i) {
		p.setPen(cols[i]);
		p.drawText(QRectF(i * width() / 3.0, b.bottom() + 4, width() / 3.0, 16), Qt::AlignCenter,
			   QString::asprintf("%+.2f", v[i]));
	}
}

void ColorWheel::moveTo(QPointF pos)
{
	if (m_drag == 1) {
		const QRectF r = wheelRect();
		double x = (pos.x() - r.center().x()) / (r.width() / 2 * 0.9);
		double y = (pos.y() - r.center().y()) / (r.height() / 2 * 0.9);
		const double m = std::hypot(x, y);
		if (m > 1)
			x /= m, y /= m;
		m_x = x;
		m_y = y;
	} else if (m_drag == 2) {
		const QRectF b = barRect();
		m_master = std::clamp((pos.x() - b.left()) / b.width() * 2 - 1, -1.0, 1.0);
	}
	update();
	emit changed();
}

void ColorWheel::mousePressEvent(QMouseEvent *e)
{
	m_drag = barRect().adjusted(-8, -8, 8, 8).contains(e->position()) ? 2 : 1;
	moveTo(e->position());
}

void ColorWheel::mouseMoveEvent(QMouseEvent *e)
{
	if (e->buttons() & Qt::LeftButton)
		moveTo(e->position());
}

void ColorWheel::mouseDoubleClickEvent(QMouseEvent *)
{
	m_x = m_y = m_master = 0;
	update();
	emit changed();
}

// --- Curves -----------------------------------------------------------------------------

#include "../core/edit/editproject.h"

CurveEditor::CurveEditor(QWidget *parent) : QWidget(parent)
{
	setMinimumSize(200, 190);
	setCursor(Qt::CrossCursor);
}

void CurveEditor::setCurves(const QVector<QPointF> curves[4])
{
	for (int i = 0; i < 4; ++i)
		m_c[i] = curves[i];
	update();
}

void CurveEditor::setChannel(int ch)
{
	m_ch = std::clamp(ch, 0, 3);
	update();
}

QRectF CurveEditor::area() const
{
	const double s = std::min(width() - 12.0, height() - 12.0);
	return QRectF((width() - s) / 2, 6, s, s);
}

QPointF CurveEditor::toCurve(QPointF w) const
{
	const QRectF a = area();
	return QPointF(std::clamp((w.x() - a.left()) / a.width(), 0.0, 1.0), std::clamp(1 - (w.y() - a.top()) / a.height(), 0.0, 1.0));
}

QPointF CurveEditor::toWidget(QPointF c) const
{
	const QRectF a = area();
	return QPointF(a.left() + c.x() * a.width(), a.bottom() - c.y() * a.height());
}

int CurveEditor::pointAt(QPointF w) const
{
	for (int i = 0; i < m_c[m_ch].size(); ++i)
		if (QLineF(toWidget(m_c[m_ch][i]), w).length() < 9)
			return i;
	return -1;
}

void CurveEditor::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const QRectF a = area();
	p.fillRect(a, QColor("#0a1030"));
	p.setPen(QPen(QColor(126, 166, 255, 40), 1));
	for (int i = 1; i < 4; ++i) {
		p.drawLine(QPointF(a.left() + a.width() * i / 4, a.top()), QPointF(a.left() + a.width() * i / 4, a.bottom()));
		p.drawLine(QPointF(a.left(), a.top() + a.height() * i / 4), QPointF(a.right(), a.top() + a.height() * i / 4));
	}
	p.setPen(QPen(QColor(255, 255, 255, 50), 1, Qt::DashLine));
	p.drawLine(a.bottomLeft(), a.topRight());
	static const QColor cols[4] = {QColor("#FFFFFF"), QColor("#FF3D57"), QColor("#22C55E"), QColor("#1A5BFF")};
	// The other channels, faint; the one edited, bright.
	for (int pass = 0; pass < 2; ++pass)
		for (int ch = 0; ch < 4; ++ch) {
			if ((pass == 1) != (ch == m_ch))
				continue;
			QPainterPath path;
			for (int i = 0; i <= 100; ++i) {
				const double x = i / 100.0;
				const QPointF w = toWidget(QPointF(x, edit::curveAt(m_c[ch], x)));
				if (i == 0)
					path.moveTo(w);
				else
					path.lineTo(w);
			}
			QColor col = cols[ch];
			col.setAlpha(ch == m_ch ? 255 : 70);
			p.setPen(QPen(col, ch == m_ch ? 2 : 1));
			p.drawPath(path);
		}
	p.setBrush(QColor("#FFD60A"));
	p.setPen(QPen(QColor("#0D1846"), 1.5));
	for (const QPointF &pt : m_c[m_ch])
		p.drawEllipse(toWidget(pt), 5, 5);
}

void CurveEditor::mousePressEvent(QMouseEvent *e)
{
	m_drag = pointAt(e->position());
	if (m_drag < 0) {
		QVector<QPointF> &c = m_c[m_ch];
		const QPointF np = toCurve(e->position());
		const double y = edit::curveAt(c, np.x()); // a new point lands on the curve
		c.push_back(QPointF(np.x(), std::abs(y - np.y()) < 0.08 ? y : np.y()));
		std::sort(c.begin(), c.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
		m_drag = pointAt(toWidget(QPointF(np.x(), c[0].y())));
		for (int i = 0; i < c.size(); ++i)
			if (std::abs(c[i].x() - np.x()) < 1e-9)
				m_drag = i;
		emit changed();
	}
	update();
}

void CurveEditor::mouseMoveEvent(QMouseEvent *e)
{
	if (m_drag < 0)
		return;
	QVector<QPointF> &c = m_c[m_ch];
	QPointF np = toCurve(e->position());
	// Points keep their order.
	const double lo = m_drag > 0 ? c[m_drag - 1].x() + 0.01 : 0, hi = m_drag + 1 < c.size() ? c[m_drag + 1].x() - 0.01 : 1;
	np.setX(std::clamp(np.x(), lo, hi));
	c[m_drag] = np;
	update();
	emit changed();
}

void CurveEditor::mouseReleaseEvent(QMouseEvent *)
{
	m_drag = -1;
}

void CurveEditor::mouseDoubleClickEvent(QMouseEvent *e)
{
	const int i = pointAt(e->position());
	if (i >= 0) {
		m_c[m_ch].remove(i);
		m_drag = -1;
		update();
		emit changed();
	}
}

// --- Scopes -----------------------------------------------------------------------------

ScopeView::ScopeView(QWidget *parent) : QWidget(parent)
{
	setMinimumHeight(150);
}

void ScopeView::setImage(const QImage &img)
{
	if (!isVisible())
		return;
	m_src = img.scaled(std::min(img.width(), 360), std::min(img.height(), 200), Qt::IgnoreAspectRatio, Qt::FastTransformation)
			.convertToFormat(QImage::Format_RGB32);
	rebuild();
	update();
}

void ScopeView::setMode(int mode)
{
	m_mode = mode;
	rebuild();
	update();
}

void ScopeView::rebuild()
{
	if (m_src.isNull())
		return;
	const int W = 360, H = 200;
	// Counts per cell, then a soft glow like a real scope.
	QVector<int> acc(W * H * 3, 0);
	auto add = [&](int x, int y, int ch) {
		if (x >= 0 && x < W && y >= 0 && y < H)
			++acc[(y * W + x) * 3 + ch];
	};
	const int sw = m_src.width(), sh = m_src.height();
	QVector<int> hist(256 * 3, 0);
	for (int y = 0; y < sh; ++y) {
		const QRgb *l = reinterpret_cast<const QRgb *>(m_src.constScanLine(y));
		for (int x = 0; x < sw; ++x) {
			const int r = qRed(l[x]), g = qGreen(l[x]), b = qBlue(l[x]);
			if (m_mode == 0) {
				const int yv = (r * 54 + g * 183 + b * 19) >> 8;
				const int px = x * W / sw, py = H - 1 - yv * (H - 1) / 255;
				add(px, py, 0), add(px, py, 1), add(px, py, 2);
			} else if (m_mode == 1) {
				const int px = x * (W / 3) / sw;
				add(px, H - 1 - r * (H - 1) / 255, 0);
				add(W / 3 + px, H - 1 - g * (H - 1) / 255, 1);
				add(2 * (W / 3) + px, H - 1 - b * (H - 1) / 255, 2);
			} else if (m_mode == 2) {
				const double cb = -0.1146 * r - 0.3854 * g + 0.5 * b, cr = 0.5 * r - 0.4542 * g - 0.0458 * b; // ±127
				const int px = W / 2 + int(cb / 128.0 * (H / 2 - 4)), py = H / 2 - int(cr / 128.0 * (H / 2 - 4));
				add(px, py, 0), add(px, py, 1), add(px, py, 2);
			} else {
				++hist[r], ++hist[256 + g], ++hist[512 + b];
			}
		}
	}
	m_scope = QImage(W, H, QImage::Format_RGB32);
	m_scope.fill(QColor("#060a1f"));
	if (m_mode == 3) {
		QPainter p(&m_scope);
		p.setRenderHint(QPainter::Antialiasing);
		const int mx = std::max(1, *std::max_element(hist.begin(), hist.end()));
		static const QColor cols[3] = {QColor(255, 61, 87, 150), QColor(34, 197, 94, 150), QColor(26, 91, 255, 170)};
		p.setCompositionMode(QPainter::CompositionMode_Plus);
		for (int ch = 0; ch < 3; ++ch) {
			QPainterPath path;
			path.moveTo(0, H);
			for (int i = 0; i < 256; ++i)
				path.lineTo(i * (W - 1) / 255.0, H - std::sqrt(double(hist[ch * 256 + i]) / mx) * (H - 6));
			path.lineTo(W, H);
			p.fillPath(path, cols[ch]);
		}
		return;
	}
	const double gainK = 4.0 * W * H / std::max(1, sw * sh) + 6;
	for (int y = 0; y < H; ++y) {
		QRgb *o = reinterpret_cast<QRgb *>(m_scope.scanLine(y));
		for (int x = 0; x < W; ++x) {
			const int *a = &acc[(y * W + x) * 3];
			if (!a[0] && !a[1] && !a[2])
				continue;
			auto lv = [&](int n) { return std::min(255, int(std::sqrt(n * gainK) * 16)); };
			if (m_mode == 1) {
				const int ch = x < W / 3 ? 0 : x < 2 * W / 3 ? 1 : 2;
				const int v = lv(a[ch]);
				o[x] = ch == 0 ? qRgb(v, v / 4, v / 4) : ch == 1 ? qRgb(v / 4, v, v / 3) : qRgb(v / 4, v / 3, v);
			} else {
				const int v = lv(a[0]);
				o[x] = qRgb(v * 3 / 4, v, v * 3 / 4);
			}
		}
	}
	// Graticule.
	QPainter p(&m_scope);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(QColor(126, 166, 255, 60), 1));
	if (m_mode == 2) {
		const QPointF c(W / 2.0, H / 2.0);
		const double R = H / 2.0 - 4;
		p.drawEllipse(c, R, R);
		p.drawEllipse(c, R * 0.75, R * 0.75);
		p.drawLine(QPointF(c.x() - R, c.y()), QPointF(c.x() + R, c.y()));
		p.drawLine(QPointF(c.x(), c.y() - R), QPointF(c.x(), c.y() + R));
		// Skin tone line (about 123° on a vectorscope).
		p.setPen(QPen(QColor(255, 214, 10, 150), 1));
		const double a = qDegreesToRadians(123.0);
		p.drawLine(c, c + QPointF(-std::cos(a) * R * -1, -std::sin(a) * R));
		// Primary and secondary targets.
		const QColor tc[6] = {Qt::red, Qt::yellow, Qt::green, Qt::cyan, Qt::blue, Qt::magenta};
		const int rgb[6][3] = {{191, 0, 0}, {191, 191, 0}, {0, 191, 0}, {0, 191, 191}, {0, 0, 191}, {191, 0, 191}};
		for (int i = 0; i < 6; ++i) {
			const double r = rgb[i][0], g = rgb[i][1], b = rgb[i][2];
			const double cb = -0.1146 * r - 0.3854 * g + 0.5 * b, cr = 0.5 * r - 0.4542 * g - 0.0458 * b;
			const QPointF t(c.x() + cb / 128.0 * R, c.y() - cr / 128.0 * R);
			p.setPen(QPen(tc[i], 1));
			p.drawRect(QRectF(t.x() - 4, t.y() - 4, 8, 8));
		}
	} else {
		for (int i = 0; i <= 4; ++i)
			p.drawLine(QPointF(0, i * (H - 1) / 4.0), QPointF(W, i * (H - 1) / 4.0));
		if (m_mode == 1) {
			p.drawLine(QPointF(W / 3.0, 0), QPointF(W / 3.0, H));
			p.drawLine(QPointF(2 * W / 3.0, 0), QPointF(2 * W / 3.0, H));
		}
	}
}

void ScopeView::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor("#060a1f"));
	if (!m_scope.isNull())
		p.drawImage(rect(), m_scope);
	p.setPen(QColor(126, 166, 255, 140));
	p.setFont(QFont("DM Sans", 8));
	if (m_mode == 0 || m_mode == 1) {
		p.drawText(QPointF(4, 11), "100");
		p.drawText(QPointF(4, height() - 4), "0");
	}
}
