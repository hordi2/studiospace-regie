#include "railbutton.h"
#include "theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QtMath>

RailButton::RailButton(const QString &text, QWidget *parent) : QPushButton(text, parent)
{
	setObjectName("railBtn");
	setCursor(Qt::PointingHandCursor);
	setFixedSize(56, 52);
	setFocusPolicy(Qt::NoFocus);
}

void RailButton::enterEvent(QEnterEvent *)
{
	m_hover = true;
	update();
}

void RailButton::leaveEvent(QEvent *)
{
	m_hover = false;
	update();
}

// Draws the icon named by glyph in a 22×22 box centred on c.
static void drawIcon(QPainter &p, const QString &g, QPointF c)
{
	const QRectF b(c.x() - 11, c.y() - 11, 22, 22);
	auto rr = [&](QRectF r, qreal rad = 2.5) { p.drawRoundedRect(r, rad, rad); };
	if (g == QStringLiteral("▢")) { // une caméra
		rr(b.adjusted(1, 4, -1, -4));
	} else if (g == QStringLiteral("▦")) { // grille
		const qreal w = 9, h = 6.5;
		for (int i = 0; i < 2; ++i)
			for (int j = 0; j < 2; ++j)
				rr(QRectF(b.left() + 1 + i * (w + 2), b.top() + 3.5 + j * (h + 2), w, h), 1.5);
	} else if (g == QStringLiteral("◧")) { // réalisateur
		rr(QRectF(b.left() + 1, b.top() + 4, 13, 14), 2);
		rr(QRectF(b.left() + 16, b.top() + 4, 5, 6), 1.2);
		rr(QRectF(b.left() + 16, b.top() + 12, 5, 6), 1.2);
	} else if (g == QStringLiteral("✦")) { // habillage
		QPainterPath s;
		s.moveTo(c.x(), b.top() + 2);
		s.quadTo(c.x() + 1.5, c.y() - 1.5, b.right() - 2, c.y());
		s.quadTo(c.x() + 1.5, c.y() + 1.5, c.x(), b.bottom() - 2);
		s.quadTo(c.x() - 1.5, c.y() + 1.5, b.left() + 2, c.y());
		s.quadTo(c.x() - 1.5, c.y() - 1.5, c.x(), b.top() + 2);
		p.drawPath(s);
	} else if (g == QStringLiteral("◈")) { // réalisateur auto
		p.drawEllipse(c, 9, 9);
		p.drawLine(QPointF(c.x(), c.y() - 5), QPointF(c.x(), c.y()));
		p.drawLine(QPointF(c.x(), c.y()), QPointF(c.x() + 4, c.y() + 3));
		p.drawLine(QPointF(c.x() - 9, c.y() - 9) + QPointF(1, 1), QPointF(c.x() - 5, c.y() - 9));
	} else if (g == QStringLiteral("＋") || g == QStringLiteral("+")) {
		rr(b.adjusted(2, 2, -2, -2), 5);
		p.drawLine(QPointF(c.x(), c.y() - 5), QPointF(c.x(), c.y() + 5));
		p.drawLine(QPointF(c.x() - 5, c.y()), QPointF(c.x() + 5, c.y()));
	} else if (g == QStringLiteral("⧉")) { // multiview
		rr(b.adjusted(1, 2, -1, -5), 2);
		p.drawLine(QPointF(c.x(), b.top() + 2), QPointF(c.x(), b.bottom() - 5));
		p.drawLine(QPointF(b.left() + 1, c.y() - 1.5), QPointF(b.right() - 1, c.y() - 1.5));
		p.drawLine(QPointF(c.x() - 4, b.bottom() - 1), QPointF(c.x() + 4, b.bottom() - 1));
	} else if (g == QStringLiteral("▯")) { // 9:16
		rr(QRectF(c.x() - 6, b.top() + 1, 12, 20), 2.5);
		p.drawLine(QPointF(c.x() - 2, b.bottom() - 3.5), QPointF(c.x() + 2, b.bottom() - 3.5));
	} else if (g == QStringLiteral("◎")) { // PTZ
		rr(QRectF(b.left() + 3, b.top() + 3, 16, 11), 3);
		p.drawEllipse(QPointF(c.x(), b.top() + 8.5), 3, 3);
		p.drawLine(QPointF(c.x(), b.top() + 14), QPointF(c.x(), b.bottom() - 3));
		p.drawLine(QPointF(c.x() - 5, b.bottom() - 2), QPointF(c.x() + 5, b.bottom() - 2));
	} else if (g == QStringLiteral("◉")) { // invités
		p.drawEllipse(QPointF(c.x() - 3, c.y() - 4), 3.5, 3.5);
		QPainterPath s;
		s.moveTo(b.left() + 1, b.bottom() - 2);
		s.cubicTo(b.left() + 1, c.y() + 1, c.x() - 5, c.y() + 1, c.x() - 3, c.y() + 1);
		s.cubicTo(c.x() - 1, c.y() + 1, c.x() + 5, c.y() + 1, c.x() + 5, b.bottom() - 2);
		p.drawPath(s);
		p.drawEllipse(QPointF(c.x() + 6, c.y() - 5), 2.5, 2.5);
		p.drawLine(QPointF(c.x() + 7, c.y() + 1), QPointF(b.right() - 1, c.y() + 5));
	} else if (g == QStringLiteral("✂")) { // montage
		p.drawEllipse(QPointF(b.left() + 5, b.bottom() - 5), 3.5, 3.5);
		p.drawEllipse(QPointF(b.right() - 5, b.bottom() - 5), 3.5, 3.5);
		p.drawLine(QPointF(b.left() + 7.5, b.bottom() - 7.5), QPointF(b.right() - 4, b.top() + 2));
		p.drawLine(QPointF(b.right() - 7.5, b.bottom() - 7.5), QPointF(b.left() + 4, b.top() + 2));
	} else if (g == QStringLiteral("▣")) { // webcam
		p.drawEllipse(QPointF(c.x(), c.y() - 2), 8, 8);
		p.drawEllipse(QPointF(c.x(), c.y() - 2), 3, 3);
		p.drawLine(QPointF(c.x() - 6, b.bottom() - 1), QPointF(c.x() + 6, b.bottom() - 1));
	} else if (g == QStringLiteral("⇥")) { // SDI
		rr(QRectF(b.left() + 1, b.top() + 5, 13, 12), 2);
		p.drawLine(QPointF(c.x() + 1, c.y()), QPointF(b.right() - 1, c.y()));
		p.drawLine(QPointF(b.right() - 4, c.y() - 3), QPointF(b.right() - 1, c.y()));
		p.drawLine(QPointF(b.right() - 4, c.y() + 3), QPointF(b.right() - 1, c.y()));
	} else if (g == QStringLiteral("▤")) { // télécommande
		rr(QRectF(c.x() - 7, b.top() + 1, 14, 20), 3);
		p.drawEllipse(QPointF(c.x(), b.top() + 7), 2.5, 2.5);
		p.drawLine(QPointF(c.x() - 3, b.top() + 13), QPointF(c.x() + 3, b.top() + 13));
		p.drawLine(QPointF(c.x() - 3, b.top() + 16.5), QPointF(c.x() + 3, b.top() + 16.5));
	} else if (g == QStringLiteral("⌘")) { // scripts
		p.drawLine(QPointF(b.left() + 7, b.top() + 5), QPointF(b.left() + 2, c.y()));
		p.drawLine(QPointF(b.left() + 2, c.y()), QPointF(b.left() + 7, b.bottom() - 5));
		p.drawLine(QPointF(b.right() - 7, b.top() + 5), QPointF(b.right() - 2, c.y()));
		p.drawLine(QPointF(b.right() - 2, c.y()), QPointF(b.right() - 7, b.bottom() - 5));
		p.drawLine(QPointF(c.x() + 2, b.top() + 4), QPointF(c.x() - 2, b.bottom() - 4));
	} else if (g == QStringLiteral("❝")) { // chat
		QPainterPath s;
		s.addRoundedRect(QRectF(b.left() + 1, b.top() + 3, 20, 13), 4, 4);
		p.drawPath(s);
		p.drawLine(QPointF(b.left() + 6, b.top() + 16), QPointF(b.left() + 5, b.bottom() - 1));
		p.drawLine(QPointF(b.left() + 5, b.bottom() - 1), QPointF(b.left() + 11, b.top() + 16));
	} else if (g == QStringLiteral("❁")) { // couleur des caméras
		p.drawEllipse(QPointF(c.x(), c.y() - 4), 5.5, 5.5);
		p.drawEllipse(QPointF(c.x() - 4.5, c.y() + 3.5), 5.5, 5.5);
		p.drawEllipse(QPointF(c.x() + 4.5, c.y() + 3.5), 5.5, 5.5);
	} else if (g == QStringLiteral("◐")) { // thème
		p.drawEllipse(c, 9, 9);
		QPainterPath half;
		half.moveTo(c.x(), c.y() - 9);
		half.arcTo(QRectF(c.x() - 9, c.y() - 9, 18, 18), 90, 180);
		half.closeSubpath();
		p.fillPath(half, p.pen().color());
	} else if (g == QStringLiteral("⚙")) { // réglages
		for (int i = 0; i < 8; ++i) {
			const qreal a = qDegreesToRadians(i * 45.0);
			p.drawLine(c + QPointF(qCos(a), qSin(a)) * 6.5, c + QPointF(qCos(a), qSin(a)) * 9.5);
		}
		p.drawEllipse(c, 6.5, 6.5);
		p.drawEllipse(c, 2.5, 2.5);
	} else {
		QFont f = p.font();
		f.setPixelSize(18);
		p.setFont(f);
		p.drawText(b, Qt::AlignCenter, g);
	}
}

void RailButton::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
	const bool on = isChecked() || isDown();
	if (on || m_hover) {
		p.setPen(on ? QPen(QColor(255, 255, 255, 150), 1) : Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, on ? 22 : 14));
		p.drawRoundedRect(r, 12, 12);
	}
	const QColor ink = (on || m_hover) ? QColor(Qt::white) : theme::Muted;
	const int nl = text().indexOf('\n');
	const QString glyph = nl < 0 ? QString() : text().left(nl);
	const QString caption = nl < 0 ? text() : text().mid(nl + 1);
	p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	if (!glyph.isEmpty())
		drawIcon(p, glyph, QPointF(width() / 2.0, 19));
	QFont f = font();
	f.setPixelSize(8);
	f.setBold(true);
	f.setLetterSpacing(QFont::AbsoluteSpacing, 0.4);
	p.setFont(f);
	p.setPen(ink);
	p.drawText(QRectF(0, 34, width(), 14), Qt::AlignHCenter | Qt::AlignVCenter,
		   QFontMetrics(f).elidedText(caption, Qt::ElideRight, width() - 2));
}
