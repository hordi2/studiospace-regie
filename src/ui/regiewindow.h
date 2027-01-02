#pragma once
#include <QMainWindow>
#include <QPointer>
#include <QVector>

class Engine;
class Studio;
class AudioMixer;
class Broadcaster;
class Habillage;
class Modes;
class Vertical;
class MultiviewWindow;
class VuMeter;
class SourceDisplay;
class QLabel;
class QSlider;
class QPushButton;

// Main screen of the software ("la régie"), following interface v5:
// program large on the left, preview + controls on the right, shots below.
class RegieWindow : public QMainWindow {
	Q_OBJECT
public:
	RegieWindow(Engine *engine, Studio *studio, AudioMixer *mixer, Broadcaster *broadcaster,
		    Habillage *habillage, Modes *modes, Vertical *vertical, class Moments *moments,
		    class Transcriber *transcriber, class AutoDirector *director, QWidget *parent = nullptr);
	void openMontage(); // studio de montage (touche F)
	void openMultiviewForTest(); // --ecrans-test: multiview à côté de la régie
	void openAddSource();
	void openRecordingInMontage(const QString &recording);
	void openReperes(); // liste des repères (touche G)

protected:
	void keyPressEvent(class QKeyEvent *e) override;
	void paintEvent(class QPaintEvent *e) override;

private:
	class Ptz *m_shotPtz = nullptr;
	QWidget *buildTopBar();
	QWidget *buildProgram();
	QWidget *buildPreview();
	QWidget *buildDirectorPanel(); // drawer page: réalisateur auto
	QWidget *buildHabillagePanel(); // drawer page: graphics
	QWidget *buildControlBar();     // bottom capsule: transition, repères, couper / auto
	QWidget *buildRail();           // thin left rail: views, drawers, tools
	QPushButton *railButton(const QString &glyph, const QString &text, const QString &tip);
	void setView(int view);         // 0 une caméra, 1 grille, 2 réalisateur
	void chooseGrid(QWidget *anchor); // grid arrangement menu
	void showDrawer(int page);      // -1 closed, 0 habillage, 1 réalisateur auto
	void toggleTheme();
	class QVBoxLayout *m_railTools = nullptr;
	class QGridLayout *m_center = nullptr;
	QWidget *m_programW = nullptr, *m_previewW = nullptr;
	class QStackedWidget *m_drawer = nullptr;
	class QFrame *m_drawerBox = nullptr;
	class ShotBar *m_bar = nullptr;
	QVector<QPushButton *> m_viewButtons;
	QPushButton *m_habBtn = nullptr, *m_dirBtn = nullptr, *m_transBtn = nullptr;
	QLabel *m_programInfo = nullptr;
	int m_view = 2;
	QWidget *buildAudioPanel();
	void refreshTitles();
	void rebuildAudio();
	void openAudioConsole();
	void openCompose();
	void openCamerasColor();   // colour of all the cameras at once
	void openDiffusion();
	void toggleRecording();
	void openViewEditor(int shot);
	void openSceneEditor(int shot);
	void openTransitions(int shot = -1);
	void openSources();
	void addMenu(QWidget *anchor);
	void refreshStatus();
	void openHabillage();
	void openModes();
	void openSettings();
	void openVertical();
	void openMoments();
	void openPtz();
	void openGuests();
	void openRemote();
	void openChat();
	void openScripts();
	class ScriptHost *m_scripts = nullptr;
	class UndoStack *m_undo = nullptr;
	class LiveChat *m_chat = nullptr;
	QPointer<class ChatDialog> m_chatDialog;
	class Remote *m_remote = nullptr;
	void writeMarkers();
	QString m_recFile;
	qint64 m_recStartMs = 0;
	void openSubtitles();
	void showSubtitle(const QString &text, bool final);
	void highlight(bool automatic = false);
	void detectApplause(); // every 100 ms: loud burst over the room = automatic moment
	void collectLines();   // lines said during the newest clip
	QVector<QPair<qint64, QString>> m_spoken; // (end, sentence) in régie time, last minutes
	double m_shortDb = -60, m_longDb = -60;
	qint64 m_loudSince = -1, m_lastMomentMs = -100000;
	void toggleMultiview();
	void applyScreens();
	void refreshMode();
	void rebuildGraphics();

	Engine *m_engine;
	class CameraBar *m_cameraBar = nullptr;
	Studio *m_studio;
	AudioMixer *m_mixer;
	Broadcaster *m_broadcaster;
	class IsoRecorder *m_iso = nullptr;
	class Replay *m_replay = nullptr;
	class QPushButton *m_replayButton = nullptr; // "Ralenti" / "Retour au direct"
	QPointer<class StudioMontage> m_montageWin;
	void showMontage(const QString &project);
	void playReplay();
	Habillage *m_habillage;
	Modes *m_modes;
	Vertical *m_vertical;
	class Moments *m_moments;
	class Transcriber *m_transcriber;
	class AutoDirector *m_director;
	class FaceTracker *m_faceTrack = nullptr;
	class SubjectTracker *m_subjects = nullptr;
	void openSubjects();
	void onGlobalKey(int id);
	bool m_subtitlesOnAir = true;
	class QCheckBox *m_directorToggle = nullptr;
	QLabel *m_directorInfo = nullptr;
	QPushButton *m_momentsButton = nullptr;
	QPointer<MultiviewWindow> m_multiview;
	QPushButton *m_modeButton = nullptr;
	QSlider *m_durSlider = nullptr;
	QLabel *m_durLabel = nullptr;
	QVector<QPair<QString, QPushButton *>> m_kindButtons;
	class QGridLayout *m_gfxGrid = nullptr;
	QPushButton *m_recChip = nullptr, *m_liveChip = nullptr;
	VuMeter *m_masterMeter = nullptr;
	SourceDisplay *m_previewDisplay = nullptr;
	QLabel *m_programName = nullptr, *m_programSub = nullptr;
	QLabel *m_previewName = nullptr, *m_previewSub = nullptr;
	QLabel *m_engineChip = nullptr, *m_diskChip = nullptr, *m_clockChip = nullptr;
	QLabel *m_markerInfo = nullptr;
	QSlider *m_tbar = nullptr;
	QVector<QPushButton *> m_transitionButtons;
	QPixmap m_ribbon;
	class QHBoxLayout *m_meters = nullptr;
	class SceneEditor *m_sceneEditor = nullptr;

	// Studio layout (RÉAL.): preview | transitions | programme, scenes below,
	// the sources of the scene and the 9:16 phone at the right.
	QWidget *buildTransitionColumn();
	void chooseTransitionKind(const QString &id); // asks for the video of a stinger the first time
	void refreshTransitionColumn();
	void setPlacing(bool on);       // the preview picture worked with the mouse
	void addNewSourceTo(int shot);  // « Ajouter une source », then into this scene
	void setPhoneShown(bool on);
	class SourcesPanel *m_sourcesPanel = nullptr;
	class PhoneMonitor *m_phone = nullptr;
	QWidget *m_side = nullptr;      // right column: phone + sources
	QWidget *m_transCol = nullptr;
	QSlider *m_tbar2 = nullptr, *m_durSlider2 = nullptr;
	QLabel *m_durLabel2 = nullptr;
	QPushButton *m_phoneBtn = nullptr, *m_placeBtn = nullptr;
	QVector<QPair<QString, QPushButton *>> m_quickTrans;
	QVector<QWidget *> m_ctrlTrans; // transition cells of the bottom bar (hidden when the column shows them)
	class QStackedWidget *m_previewStack = nullptr;
	class SceneCanvas *m_previewCanvas = nullptr;
};
