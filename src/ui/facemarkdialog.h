#pragma once
#include <QDialog>
#include <QImage>
#include <QVector>
#include <QWidget>

class Studio;
class AutoDirector;
class AudioMixer;
class Engine;
class QComboBox;
class QVBoxLayout;
class QTimer;

// "Repérer les visages": on one wide camera, the director clicks on each
// face and gives it its microphone. Each face becomes a tight shot cut out
// of the same camera (a "view"), and the automatic director shows it when
// that voice speaks. One 4K camera can film a whole podcast table.
class FaceMarkDialog : public QDialog {
	Q_OBJECT
public:
	struct Mark {
		QString name;
		QString voice;      // microphone that calls this face ("" = none)
		double cx = 0.5, cy = 0.4;
		double zoom = 2.0;  // 1.6 large, 2.0 medium, 2.6 tight
		QString existing;   // name of the shot already made for it
	};
	FaceMarkDialog(Studio *studio, AutoDirector *director, AudioMixer *mixer, Engine *engine,
		       QWidget *parent = nullptr);

	// For captures and tests: pick the camera and place marks.
	void setCamera(int shot);
	void addMark(double cx, double cy, const QString &voice = QString());
	// Finds the faces in the camera picture and marks the new ones. Returns how many were added.
	int findFaces();
	// Creates / updates the shots and the director's rules. Returns how many faces.
	int apply();

private:
	friend class FacePicture;
	void loadMarks();
	void rebuildList();
	void grabFrame();
	int cameraShot() const;

	Studio *m_studio;
	AutoDirector *m_director;
	AudioMixer *m_mixer;
	Engine *m_engine;
	QComboBox *m_camera = nullptr;
	class FacePicture *m_picture = nullptr;
	QVBoxLayout *m_list = nullptr;
	QTimer *m_timer = nullptr;
	QVector<Mark> m_marks;
	QStringList m_removed; // shots made earlier for faces that were taken away
	int m_selected = -1;
};

// The camera picture with the faces' frames drawn on it.
class FacePicture : public QWidget {
	Q_OBJECT
public:
	explicit FacePicture(FaceMarkDialog *d);
	void setFrame(const QImage &img);
	const QImage &frame() const { return m_frame; }
	QSize sizeHint() const override { return {720, 405}; }

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *) override;

private:
	QRectF pictureRect() const;
	QRectF frameOf(const FaceMarkDialog::Mark &m) const;
	FaceMarkDialog *m_dialog;
	QImage m_frame;
	int m_drag = -1;
};
