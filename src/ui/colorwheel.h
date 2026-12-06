#pragma once
#include <QWidget>

// A colourist's wheel (lift, gamma or gain): drag the dot towards a colour to
// tint that part of the picture, the bar under it brightens or darkens it.
// Double-click resets.
class ColorWheel : public QWidget {
	Q_OBJECT
public:
	explicit ColorWheel(const QString &title, QWidget *parent = nullptr);
	// Per-channel offsets, -0.2..0.2 (what the grade stores).
	void setRgb(const double *rgb);
	void rgb(double *out) const;
	QSize sizeHint() const override { return {150, 190}; }
signals:
	void changed();

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;

private:
	QRectF wheelRect() const;
	QRectF barRect() const;
	void moveTo(QPointF p);
	QString m_title;
	double m_x = 0, m_y = 0;  // dot, -1..1
	double m_master = 0;      // -1..1
	int m_drag = 0;
};
