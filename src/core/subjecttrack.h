#pragma once
#include <QHash>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QVector>

class Studio;
class Engine;
class QTimer;
struct obs_source;

// "Suivre une personne": a shot cut out of one fixed camera (a view) whose
// frame follows one chosen person, as a camera operator would, for a
// preacher or a singer who walks on the stage.
//
// The person is found by their face (facefind), then framed with their
// body: wide = head to feet, medium = waist up, tight = head and shoulders.
// Only faces inside the stage zone count, so the audience is never
// followed. Small moves are ignored (movement threshold), "Maintenir" stops
// the frame where it is, and a person who turns away keeps their frame.
class SubjectTracker : public QObject {
	Q_OBJECT
public:
	enum Framing { Wide, Medium, Tight };
	enum Threshold { Low, Mid, High };
	struct Follow {
		QPointF at{0.5, 0.4};   // face centre in the camera picture (0..1)
		double faceH = 0.08;    // face height (0..1 of the picture)
		bool locked = false;    // a person is chosen
		int framing = Wide;
		int threshold = Mid;
		QRectF zone;            // stage zone (0..1); empty = whole picture
		bool hold = false;      // "Maintenir le plan"
		qint64 lastSeenMs = 0;
		bool zooming = false;   // zoom on its way (hysteresis)
	};

	SubjectTracker(Studio *studio, Engine *engine, QObject *parent = nullptr);

	// All following on or off (a mode can turn it off).
	bool enabled() const { return m_enabled; }
	void setEnabled(bool on);
	void setFramingAll(int framing);
	// Follow shots, by shot name.
	QStringList shots() const { return m_follow.keys(); }
	bool isFollowShot(const QString &shot) const { return m_follow.contains(shot); }
	Follow follow(const QString &shot) const { return m_follow.value(shot); }
	void setFollow(const QString &shot, const Follow &f);
	void remove(const QString &shot);
	// Makes a follow shot out of camera shot `cam` (a view of it); returns its index.
	int createShot(int cam);
	// Chooses the person whose face is `face` (picture coordinates 0..1).
	void lock(const QString &shot, const QRectF &face);
	void unlock(const QString &shot);
	void setHold(const QString &shot, bool on);
	bool anyHold() const;
	void setHoldAll(bool on);

	// Faces in a camera's picture, inside `zone` when it is not empty.
	QVector<QRectF> faces(struct obs_source *cam, const QRectF &zone = {}) const;
	// The frame the follow shot aims at (0..1 of the picture), for drawing.
	QRectF frameFor(const Follow &f) const;
	// One pass (also for tests). Returns how many shots moved.
	int step();

	static QString framingLabel(int f);
	static QString thresholdLabel(int t);

signals:
	void changed();
	void enabledChanged(bool on);

private:
	int indexOf(const QString &shot) const;
	void save() const;
	void load();
	Studio *m_studio;
	Engine *m_engine;
	QTimer *m_timer;
	QHash<QString, Follow> m_follow;
	bool m_enabled = true;
};
