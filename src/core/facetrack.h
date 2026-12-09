#pragma once
#include <QObject>
#include <QHash>
#include <QPointF>

class Studio;
class AutoDirector;
class Engine;
class QTimer;

// "Suivre les visages": the tight shots made by "Repérer les visages" follow
// their person. Twice a second the tracker looks for the faces in each wide
// camera's picture and slides every face view, gently, towards the face
// nearest to it. Small moves are ignored, so the frame stays calm; a face
// that left (stood up, turned away) leaves its view where it was.
class FaceTracker : public QObject {
	Q_OBJECT
public:
	FaceTracker(Studio *studio, AutoDirector *director, Engine *engine, QObject *parent = nullptr);
	bool enabled() const { return m_on; }
	void setEnabled(bool on);
	// One pass (also for tests). Returns how many views moved.
	int step();

signals:
	void enabledChanged(bool on);

private:
	Studio *m_studio;
	AutoDirector *m_director;
	Engine *m_engine;
	QTimer *m_timer;
	bool m_on = false;
	QHash<QString, QPointF> m_target; // shot name → smoothed face centre
};
