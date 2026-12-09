#pragma once
#include <QDialog>
#include <QImage>
#include <QRectF>
#include <QVector>
#include <QWidget>

struct obs_source;
class Studio;
class Engine;
class SubjectTracker;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

// "Suivre une personne": choose the camera, click the person to follow,
// draw the stage zone, pick the framing and the movement threshold.
class SubjectDialog : public QDialog {
	Q_OBJECT
public:
	SubjectDialog(Studio *studio, Engine *engine, SubjectTracker *tracker, QWidget *parent = nullptr);
	// For tests and captures.
	void selectShot(int shot);
	bool lockFace(int i);
	void setZone(const QRectF &z);

private:
	friend class SubjectPicture;
	void refreshShots();
	void refreshFrame();
	void refreshControls();
	QString current() const; // follow shot in use, "" = none
	struct obs_source *camera() const;
	Studio *m_studio;
	Engine *m_engine;
	SubjectTracker *m_tracker;
	QComboBox *m_shot = nullptr, *m_framing = nullptr, *m_threshold = nullptr;
	QPushButton *m_unlock = nullptr, *m_zone = nullptr, *m_clearZone = nullptr, *m_hold = nullptr;
	QLabel *m_state = nullptr;
	class SubjectPicture *m_picture = nullptr;
	QTimer *m_timer = nullptr;
	QVector<QRectF> m_faces;
	bool m_drawZone = false;
};

class SubjectPicture : public QWidget {
	Q_OBJECT
public:
	explicit SubjectPicture(SubjectDialog *d);
	void setFrame(const QImage &img);
	QSize sizeHint() const override { return {760, 428}; }

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	QRectF pictureRect() const;
	QPointF toUnit(const QPointF &p) const;
	QRectF toWidget(const QRectF &u) const;
	SubjectDialog *m_dialog;
	QImage m_frame;
	QPointF m_dragFrom{-1, -1}, m_dragTo;
};
