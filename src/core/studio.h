#pragma once
#include <obs.h>
#include <QElapsedTimer>
#include <QJsonArray>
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
//  - "libre": a free scene, every element placed by hand (move, size, turn,
//    crop, frame, layers); applyLayout leaves it alone.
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
	QString transition;            // transition used to bring this scene on air ("" = the régie's)
	int transitionMs = 0;          // its length (0 = the régie's)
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

	// Sources and free scenes ------------------------------------------------
	// Every input of the régie sits in the source library, whether a scene
	// shows it or not: importing a camera, a video or a picture no longer makes
	// a shot by itself. A scene then takes as many sources as wanted, placed by
	// hand ("libre" layout).
	const QVector<obs_source_t *> &library() const { return m_library; }
	void addToLibrary(obs_source_t *src);
	// Takes the source out of the library and out of every scene.
	void removeFromLibrary(obs_source_t *src);
	int scenesUsing(obs_source_t *src) const;
	// New empty free scene.
	int addScene(const QString &name, const QString &group = {});
	// Puts src on top of the scene, fitted inside the picture (the scene
	// becomes free if it was a view or a fixed composition).
	obs_sceneitem_t *addToScene(int shot, obs_source_t *src);
	void makeFree(int shot);
	// Duplicate of a scene (same sources, same places).
	int duplicateScene(int shot);
	// The scene's elements, bottom to top, as JSON (source, place, size,
	// rotation, crop, frame, shown, locked) and back. Used for saving, undo
	// in the scene editor and duplicates.
	QJsonArray sceneState(int shot) const;
	void setSceneState(int shot, const QJsonArray &items);
	// The scene editor changed elements: saved, tiles refreshed.
	void sceneEdited(int shot);
	// Same place, size, turn, crop and layer, another source (puts a frame
	// around an element, or takes it away). Returns the new element.
	obs_sceneitem_t *replaceItemSource(int shot, obs_sceneitem_t *item, obs_source_t *src);
	// Scenes that can go inside this one (not itself, not one that already holds it).
	QVector<int> nestableScenes(int shot) const;
	// Another scene as one element of this one (like OBS « Scène »), whole picture.
	obs_sceneitem_t *addSceneToScene(int shot, int other);
	// Filters of a source (scenes too) to / from the project file.
	static obs_data_array_t *saveFilters(obs_source_t *src);
	static void loadFilters(obs_source_t *src, obs_data_array_t *arr);
	void setSceneTransition(int shot, const QString &key, int ms);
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
	// Every transition with its variants (directions, 32 wipe shapes…), for
	// the Transitions panel. Key = "id" or "id:variant".
	struct TransitionChoice {
		QString key, label, family;
	};
	static QVector<TransitionChoice> allTransitions();
	static QString transitionLabel(const QString &key);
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
	void libraryChanged();
	void sceneChanged(int shot); // elements of a free scene moved, added or removed

private:
	int insertShot(const Shot &s);
	void restoreShot(int at, const Shot &s); // undo of removeShot
	class UndoStack *m_undo = nullptr;
	void applyLayout(Shot &s, bool force);
	void applyLayouts();
	void takeProgram(int index);
	void applyTransition(const QString &key, int ms);
	static void onTransitionStop(void *data, calldata_t *cd);

	uint32_t m_width, m_height;
	QVector<Shot> m_shots;
	QVector<obs_source_t *> m_library; // one reference each
	void refreshInput(Shot &s);
	QString m_baseTransition; // the régie's choice, back after a scene's own transition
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
