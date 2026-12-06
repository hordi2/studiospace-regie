#include "colorwheel.h"
#include <QConicalGradient>
#include <QMouseEvent>
#include <QPainter>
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
