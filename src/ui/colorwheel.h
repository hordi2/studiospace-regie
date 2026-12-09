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

#include <QImage>
#include <QPointF>
#include <QVector>

// DaVinci's custom curves: one curve for all channels (Y) and one per channel.
// Click to add a point, drag it, double-click a point to remove it.
class CurveEditor : public QWidget {
	Q_OBJECT
public:
	explicit CurveEditor(QWidget *parent = nullptr);
	void setCurves(const QVector<QPointF> curves[4]);
	QVector<QPointF> curve(int channel) const { return m_c[channel]; }
	int channel() const { return m_ch; }
	void setChannel(int ch);
	QSize sizeHint() const override { return {260, 230}; }
signals:
	void changed();

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;

private:
	QRectF area() const;
	QPointF toCurve(QPointF w) const;
	QPointF toWidget(QPointF c) const;
	int pointAt(QPointF w) const;
	QVector<QPointF> m_c[4];
	int m_ch = 0;
	int m_drag = -1;
};

// Scopes, as on DaVinci's colour page: waveform (brightness across the
// picture), RGB parade, vectorscope (hue and saturation, with the skin line)
// and histogram.
class ScopeView : public QWidget {
	Q_OBJECT
public:
	explicit ScopeView(QWidget *parent = nullptr);
	void setImage(const QImage &img);
	void setMode(int mode); // 0 waveform, 1 parade, 2 vectorscope, 3 histogram
	QSize sizeHint() const override { return {280, 180}; }

protected:
	void paintEvent(QPaintEvent *) override;

private:
	void rebuild();
	QImage m_src, m_scope;
	int m_mode = 0;
};
