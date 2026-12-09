#pragma once
#include <obs.h>
#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QTimer>
#include <QString>
#include <QStringList>
#include <QVector>

// A "plan": one shot the director can put on air (a camera, a phone, a media…).
// Each shot is a libobs scene, so it can later hold several layers (habillage).
// How a shot frames its input(s).
//  - "single": one input; zoom / centre make a "view" (a zoom inside the
//    picture, lossless as long as the input has the pixels).
//  - "duo", "pip" (picture in picture), "trio": several inputs composed.
struct ShotLayout {
	QString kind = "single";
	double zoom = 1.0;           // single only, 1 = whole picture
	double cx = 0.5, cy = 0.5;   // single only, centre of the view in the input (0..1)
};

struct Shot {
	QString name;     // "Plan large"
	QString subtitle; // "CAM 1"
	QString group;    // tab it belongs to: "Duo", "Gros plans"…
	obs_scene_t *scene = nullptr;
	obs_source_t *input = nullptr; // main input of the shot (not owned)
	ShotLayout layout;
	QSize applied;                 // input size the layout was last computed for
};

struct TransitionKind {
	QString id;    // libobs transition id
	QString label; // shown on the button
};

// Moment the director flags while live, used later for clips and editing.
// Highlight = ★ moment fort, Cut = ✂ start/end of a passage to remove,
// Chapter = start of a chapter (YouTube chapters, editing).
struct Marker {
	enum Kind { Highlight, Cut, Chapter } kind;
	qint64 msFromStart;
	QString shot;
	QString title; // chapters and named markers
};

// The régie model: shots, preview / program, transitions and markers.
// Program goes to output channel 0 through a libobs transition.
class Studio : public QObject {
	Q_OBJECT
public:
	explicit Studio(uint32_t width, uint32_t height, QObject *parent = nullptr);
	~Studio() override;

	// Shots ------------------------------------------------------------
	int addShot(const QString &name, const QString &subtitle, const QString &group,
		    obs_source_t *input);
	void addTestShots(int count, const QString &media = {});
	void setUndo(class UndoStack *u) { m_undo = u; }
	void removeShot(int i);
	void renameShot(int i, const QString &name);

	// Views and compositions (step 4) ------------------------------------
	// New shot showing the same input as shot i, zoomed in: a second "camera"
	// cut out of the first one.
	int duplicateAsView(int i);
	void setView(int i, double zoom, double cx, double cy);
	// The face tracker moves a view to follow a person: no undo step.
	void followView(int i, double cx, double cy, double zoom = -1);
	// Largest zoom that still uses only real pixels of the input (>= 1).
	double losslessZoom(int i) const;
	// New shot composing several inputs: "duo", "pip" or "trio".
	int addComposition(const QString &name, const QString &kind, const QVector<obs_source_t *> &inputs,
			   const QString &group = "Compositions");
	static int slotsFor(const QString &kind);

	// Project file: shots and their inputs, saved between sessions.
	bool save(const QString &path) const;
	bool load(const QString &path);
	const QVector<Shot> &shots() const { return m_shots; }
	QStringList groups() const;
	obs_source_t *shotSource(int i) const;

	// Preview / program -------------------------------------------------
	int preview() const { return m_preview; }
	int program() const { return m_program; }
	// Is this input in the shot on air (alone, or inside a duo / layout)?
	bool onProgram(obs_source_t *input) const;
	bool shotShows(int shot, obs_source_t *input) const; // the shot shows this input (alone or in a composition)
	void setPreview(int i);
	void cut();              // preview goes on air at once
	void autoTransition();   // preview goes on air with the current transition
	void setTBar(double t);  // manual transition, 0..1
	bool inTransition() const;
	// Something that is not a shot goes on air for a moment (a slow-motion
	// replay), with the current transition; endInsert() comes back to the
	// shot on air. A cut or a transition also ends it.
	void showInsert(obs_source_t *source);
	void endInsert();
	bool insertOnAir() const { return m_insert; }

	// Transitions --------------------------------------------------------
	static QVector<TransitionKind> transitionKinds();
	QString transitionId() const { return m_transitionId; }
	void setTransition(const QString &id);
	// Video transition ("stinger"): an animation with the logo covers the cut.
	static constexpr const char *kStinger = "obs_stinger_transition";
	QString stingerFile() const { return m_stingerFile; }
	int stingerPointMs() const { return m_stingerPointMs; }
	void setStinger(const QString &file, int cutPointMs); // also selects it
	int durationMs() const { return m_durationMs; }
	void setDurationMs(int ms) { m_durationMs = ms; emit transitionChanged(); }

	// Markers --------------------------------------------------------------
	void addMarker(Marker::Kind kind, const QString &title = QString());
	const QVector<Marker> &markers() const { return m_markers; }
	void setMarkerTitle(int i, const QString &title);
	void removeMarker(int i);
	qint64 sessionMs() const { return m_session.elapsed(); }

signals:
	void shotsChanged();
	void layoutChanged(); // a view was re-framed (saved, no need to rebuild tiles)
	void previewChanged(int index);
	void programChanged(int index);
	// A shot starts going on air: at once ("cut", 0 ms) or through a
	// transition (its libobs id and length; "manuel" for the T-bar).
	void programStarting(int index, const QString &transition, int durationMs);
	void insertChanged(bool onAir);
	void transitionChanged();
	void markerAdded(const Marker &m);
	void markersChanged(); // renamed or removed

private:
	int insertShot(const Shot &s);
	void restoreShot(int at, const Shot &s); // undo of removeShot
	class UndoStack *m_undo = nullptr;
	void applyLayout(Shot &s, bool force);
	void applyLayouts();
	void takeProgram(int index);
	static void onTransitionStop(void *data, calldata_t *cd);

	uint32_t m_width, m_height;
	QVector<Shot> m_shots;
	int m_preview = -1, m_program = -1;
	obs_source_t *m_transition = nullptr;
	QString m_transitionId = "fade_transition";
	int m_durationMs = 800;
	QString m_stingerFile;
	int m_stingerPointMs = 500;
	bool m_manual = false;
	int m_pendingProgram = -1;
	bool m_insert = false;
	QVector<Marker> m_markers;
	QElapsedTimer m_session;
	QTimer m_layoutTimer; // re-frames shots whose input size changed (cameras start late)
};
