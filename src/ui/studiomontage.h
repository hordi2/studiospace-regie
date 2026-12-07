#pragma once
#include <map>
#include "core/edit/editproject.h"
#include "core/edit/editai.h"
#include <QDialog>
#include <QImage>
#include <QThread>
#include <QWidget>
#include <atomic>
#include <memory>
#include <mutex>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTabBar;
class QTextEdit;
class QTimer;

namespace edit {
class Renderer;
class AudioMix;
class VideoReader;
}

class StudioMontage;

// Draws pictures in a background thread (its own Renderer), so the window
// stays smooth while 4K files are decoded and graded. Always shows the most
// recent request; older ones are dropped.
class ViewerWorker : public QObject {
	Q_OBJECT
public:
	ViewerWorker();
	~ViewerWorker() override;
	void request(const edit::Project &p, qint64 ms, QSize size, int mode, const QString &clipId);
signals:
	void ready(QImage img, qint64 ms);

private:
	void work();
	std::mutex m_mx;
	edit::Project m_project;
	qint64 m_ms = 0;
	QSize m_size;
	int m_mode = 0; // 0 = programme, 1 = clip alone (colour page), 2 = clip before grade, 3 = clip with window mask
	QString m_clip;
	bool m_pending = false, m_busy = false;
	std::unique_ptr<edit::Renderer> m_renderer;
};

// The viewer: the picture, a safe-area frame, and the window handles on the colour page.
class StudioViewer : public QWidget {
	Q_OBJECT
public:
	explicit StudioViewer(QWidget *parent = nullptr);
	void setImage(const QImage &img);
	void setCanvas(QSize s) { m_canvas = s; update(); }
	void setWindowEdit(edit::Window *w) { m_window = w; update(); }
	void setPicking(bool on) { m_picking = on; setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor); }
	QImage image() const { return m_img; }
	QRectF pictureRect() const;
signals:
	void windowMoved();
	void picked(QPointF frac); // pipette: where the user clicked on the picture (0..1)
	void wheelTime(int frames);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void wheelEvent(QWheelEvent *e) override;

private:
	QImage m_img;
	QSize m_canvas{1920, 1080};
	edit::Window *m_window = nullptr;
	int m_drag = 0; // 1 move centre, 2 size
	bool m_picking = false;
	QPointF m_grab;
};

// The multitrack timeline: V3-V1 on top, A1-A3 below, a ruler, the playhead.
// Drag to move, drag an edge to trim, the blade cuts, files dropped from the
// bin or the computer land where they fall. Magnetic edges.
class StudioTimeline : public QWidget {
	Q_OBJECT
public:
	explicit StudioTimeline(StudioMontage *owner, QWidget *parent = nullptr);
	void setBlade(bool on) { m_blade = on; m_trim = false; setCursor(on ? Qt::IBeamCursor : Qt::ArrowCursor); }
	// Trim tool: edges ripple (Alt: roll the cut), bodies slip (Alt: slide).
	void setTrim(bool on) { m_trim = on; m_blade = false; setCursor(Qt::ArrowCursor); }
	bool trim() const { return m_trim; }
	void setMagnet(bool on) { m_magnet = on; }
	bool magnet() const { return m_magnet; }
	bool blade() const { return m_blade; }
	void zoomBy(double f);
	void ensureVisible(qint64 ms);
	QSize sizeHint() const override { return {1200, 260}; }

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dragMoveEvent(QDragMoveEvent *e) override;
	void dropEvent(QDropEvent *e) override;

private:
	int trackAtY(double y) const;    // -1 = ruler / outside
	QVector<int> trackOrder() const; // top to bottom
	double contentHeight() const;
	double yOfTrack(int track) const;
	double trackHeight(int track) const;
	double xAt(qint64 ms) const;
	qint64 msAt(double x) const;
	qint64 snap(qint64 ms, const QString &ignoreLink) const;
	int clipAt(QPointF pos, int *edge = nullptr) const; // edge: -1 left, 1 right, 0 body

	StudioMontage *m_o;
	double m_pxPerMs = 0.06;
	qint64 m_scroll = 0; // ms at the left edge
	double m_vscroll = 0; // px scrolled down through the tracks
	bool m_vscrollUser = false;
	bool m_blade = false, m_trim = false, m_magnet = true;
	int m_dragMode = 0;  // 1 playhead, 2 move, 3 trim left, 4 trim right, 5 roll, 6 ripple head, 7 ripple tail, 8 slip, 9 slide
	qint64 m_pressMs = 0;
	QString m_dragClip;
	qint64 m_dragOffset = 0;
	edit::Project m_before;
	qint64 m_dropMs = -1;
	int m_dropTrack = -1;
	static constexpr double kHead = 64, kRuler = 26;
};

// "Studio de montage": a DaVinci Resolve-style editor in five pages
// (Médias, Montage, Couleur, Son, Export) around one viewer and one timeline.
class StudioMontage : public QDialog {
	Q_OBJECT
public:
	explicit StudioMontage(QWidget *parent = nullptr, const QString &projectFile = QString());
	~StudioMontage() override;

	edit::Project &project() { return m_p; }
	qint64 playhead() const { return m_ms; }
	void setPlayhead(qint64 ms);
	// Timeline In / Out marks (I, O) for three-point editing, -1 = none.
	qint64 markIn() const { return m_markIn; }
	qint64 markOut() const { return m_markOut; }
	void threePoint(bool insert); // F9 insert, F10 overwrite: the media chosen in the bin
	QString selected() const { return m_sel; }
	void select(const QString &clipId);
	void snapshot();         // undo point, before a change
	void changed(bool structure = true); // after a change: refresh views
	void openTimeline(const QString &id); // shows another timeline of the project
	QImage thumbnail(const QString &mediaId);
	void importFiles(const QStringList &files, int track = -1, qint64 at = -1);
	// Tests: shows every page on the open project and saves a picture of each in dir.
	int captureTour(const QString &dir);

protected:
	void keyPressEvent(QKeyEvent *e) override;
	void closeEvent(QCloseEvent *e) override;

private:
	QWidget *buildHeader();
	QWidget *buildMediaPage();
	QWidget *buildEditPanel();
	QWidget *buildInspector();
	QWidget *buildColorPanel();
	QWidget *buildColorNodes();
	QWidget *buildSoundPanel();
	void refreshMixer();       // one strip per audio track, values from the project
	void measureFilm();        // loudness of the whole film (LUFS)
	void tickMeters();
	QWidget *buildExportPage();
	QWidget *buildMulticam();
	void refreshMulticam(bool rebuild = false);
	// Multicam: shows camera `key` (1-9, 0 = programme). Playing (or with
	// `cut`): cuts at the playhead; stopped: changes the shot under it.
	void takeAngle(int key, bool cut);
	QWidget *buildMoments();
	void refreshMoments();
	// The ★ moment `i` as a project of its own, saved next to this one.
	QString makeSequence(int i, bool vertical);
	void loadProjectFile(const QString &f);
	void refreshTimelineTabs();
	void timelineMenu(QWidget *anchor);
	void tracksMenu(QWidget *anchor);
	void nestSelection();
	void showPage(int page);
	void refreshBin();
	void refreshInspector();
	void refreshKeys();
	// Key frames: the picture clip selected, or for sound its audio clip.
	edit::Clip *soundClip();
	void addKey(bool sound);
	void jumpKey(int dir, bool sound);
	void removeKey(bool sound);
	void refreshColor();
	void refreshSound();
	void refreshLooks();
	void requestFrame();
	void tick();
	void togglePlay();
	void stopPlay();
	void undo();
	void redo();
	void bladeAtPlayhead();
	void deleteSelected(bool ripple);
	void addGenerated(const QString &kind, const QString &style);
	void applyTransition(const QString &id);
	void addEffect(const QString &id);
	void newProject();
	void openProject();
	bool saveProject(bool ask = false);
	void startExport();          // the film now (one job)
	void queueExport();          // adds the current timeline and settings to the queue
	void runJobs(bool wholeQueue);
	QString exportPath(const edit::Project &p, const QString &codec) const;
	void refreshChapters();
	void autoSave();
	edit::Clip *sel();

	edit::Project m_p;
	QString m_file;
	QString m_sel;
	qint64 m_ms = 0;
	qint64 m_markIn = -1, m_markOut = -1;
	bool m_playing = false;
	qint64 m_playStartMs = 0;
	qint64 m_playClock0 = 0;
	class QElapsedTimer *m_clock = nullptr;
	QVector<edit::Project> m_undo, m_redo;
	bool m_syncing = false;
	int m_page = 1;
	bool m_dirty = false;

	QThread m_thread;
	ViewerWorker *m_worker = nullptr;
	StudioViewer *m_viewer = nullptr;
	StudioTimeline *m_timeline = nullptr;
	QTimer *m_timer = nullptr;
	QLabel *m_time = nullptr, *m_title = nullptr, *m_status = nullptr;
	QPushButton *m_playBtn = nullptr, *m_bladeBtn = nullptr, *m_refreshBtn = nullptr, *m_trimBtn = nullptr, *m_magnetBtn = nullptr;
	QButtonGroup *m_pages = nullptr;
	QStackedWidget *m_left = nullptr, *m_right = nullptr, *m_center = nullptr;
	QWidget *m_timelineBox = nullptr;
	QHash<QString, QImage> m_thumbs;

	// Media page.
	QListWidget *m_bin = nullptr, *m_binSmall = nullptr;
	QLabel *m_mediaInfo = nullptr;

	// Multicam (Montage page, first tab when the project is a live).
	class QTabWidget *m_editTabs = nullptr;
	QWidget *m_mcPage = nullptr;
	class QGridLayout *m_mcGrid = nullptr;
	QVector<class QToolButton *> m_mcBtns;
	QStringList m_mcIds;
	QLabel *m_mcInfo = nullptr;
	QWidget *m_momentsPage = nullptr;

	// Assistants (lot 3): silences, editing by the text, animated subtitles,
	// search, automatic angles, 9:16.
	QWidget *buildAiPanel();
	void refreshAi();
	void transcribeAll();        // speech recognition of the media on the timeline
	void findSilencesUi();
	void cutRanges(const QVector<edit::Range> &r, const QString &what);
	void openTextEdit();         // the film as text: deleting words cuts it
	void refreshTextEdit();
	void makeAnimatedSubtitles();
	void runSearch();
	void autoAnglesUi();
	void makeVerticalUi();
	QWidget *m_aiPage = nullptr;
	QLabel *m_aiWords = nullptr, *m_silInfo = nullptr, *m_angleInfo = nullptr, *m_vertInfo = nullptr;
	QPushButton *m_sttBtn = nullptr, *m_silCut = nullptr, *m_angleBtn = nullptr;
	QSlider *m_silThr = nullptr;
	QComboBox *m_silMin = nullptr, *m_aiSubStyle = nullptr, *m_anglePace = nullptr, *m_angleWide = nullptr;
	class QCheckBox *m_silFillers = nullptr, *m_angleRange = nullptr;
	QListWidget *m_silList = nullptr, *m_searchList = nullptr;
	QLineEdit *m_search = nullptr;
	QVector<edit::Range> m_silences;
	QDialog *m_textDlg = nullptr;
	QTextEdit *m_textView = nullptr;
	QLabel *m_textInfo = nullptr;
	QVector<edit::TimelineWord> m_textWords;
	int m_textHot = -1;
	class Transcriber *m_stt = nullptr;
	QString m_lastVertical;
	QListWidget *m_momentsList = nullptr;
	class QCheckBox *m_momentsVertical = nullptr;
	int m_momentsCount = -1;
	std::map<QString, std::unique_ptr<edit::VideoReader>> m_mcReaders;
	QTimer *m_mcTimer = nullptr;
	qint64 m_mcShownMs = -1;

	// Inspector.
	QStackedWidget *m_inspStack = nullptr;
	QLabel *m_inspTitle = nullptr;
	QDoubleSpinBox *m_xfSpin[5] = {};
	QCheckBox *m_animated = nullptr;
	QTabBar *m_tlTabs = nullptr;
	QCheckBox *m_keyOn = nullptr, *m_stabOn = nullptr;
	QSlider *m_keyS[3] = {}, *m_stabS[2] = {};
	QPushButton *m_keyPick = nullptr;
	QLabel *m_keyInfoLbl = nullptr, *m_stabInfo = nullptr;
	int m_pickFor = 0; // what the viewer's pipette is for: 1 qualifier, 2 chroma key
	void analyzeShake();
	QComboBox *m_keyEase = nullptr;
	QLabel *m_keyInfo = nullptr, *m_volKeyInfo = nullptr;
	QDoubleSpinBox *m_speed = nullptr;
	QCheckBox *m_reverse = nullptr, *m_smooth = nullptr;
	QComboBox *m_animIn = nullptr, *m_animOut = nullptr, *m_trans = nullptr;
	QDoubleSpinBox *m_animInMs = nullptr, *m_animOutMs = nullptr, *m_transMs = nullptr;
	QLineEdit *m_text = nullptr, *m_subtext = nullptr;
	QComboBox *m_style = nullptr;
	QPushButton *m_colBtn[3] = {};
	QListWidget *m_fxList = nullptr;
	QSlider *m_fxAmount = nullptr;

	// Colour page.
	QListWidget *m_looks = nullptr;
	QSlider *m_lookAmount = nullptr, *m_finish = nullptr;
	QSlider *m_prim[5] = {};
	class ColorWheel *m_wheels[3] = {};
	QButtonGroup *m_nodeGroup = nullptr;
	QStackedWidget *m_nodeStack = nullptr;
	QButtonGroup *m_shapes = nullptr;
	QSlider *m_win[9] = {};
	QCheckBox *m_winInvert = nullptr;
	class CurveEditor *m_curves = nullptr;
	class ScopeView *m_scope = nullptr;
	QCheckBox *m_qualOn = nullptr, *m_qualInvert = nullptr;
	QSlider *m_qual[11] = {};
	QPushButton *m_pickBtn = nullptr;
	QLabel *m_trackInfo = nullptr;
	edit::Window m_winView; // the window where the tracking puts it, for the viewer
	void syncWindowView();
	void trackSelected(int dir);
	void matchShotTo(const QString &refClip);
	QComboBox *m_compare = nullptr;
	QLabel *m_nodeInfo = nullptr;
	edit::Grade m_gradeClipboard;
	bool m_hasClipboard = false;

	// Sound page.
	QSlider *m_volume = nullptr;
	QDoubleSpinBox *m_fadeIn = nullptr, *m_fadeOut = nullptr;
	QCheckBox *m_mute = nullptr;
	QLabel *m_soundInfo = nullptr;
	QWidget *m_clipFx = nullptr;          // voice cleaning of the selected clip
	class QVBoxLayout *m_mixerLay = nullptr;
	QVector<QWidget *> m_strips;
	QWidget *m_masterBox = nullptr;
	QLabel *m_loudInfo = nullptr;
	QTimer *m_meterTimer = nullptr;
	double m_measuredLufs = 0;
	bool m_metersDemo = false;            // captures: meters without a sound card

	// Export page.
	QButtonGroup *m_fmt = nullptr, *m_quality = nullptr;
	QComboBox *m_fps = nullptr;
	QCheckBox *m_burn = nullptr;
	QComboBox *m_subStyle = nullptr;
	QLineEdit *m_outName = nullptr;
	QComboBox *m_codec = nullptr;
	QCheckBox *m_gpu = nullptr;
	class QPlainTextEdit *m_chapters = nullptr;
	class QListWidget *m_queueList = nullptr;
	struct ExportJob {
		edit::Project project;
		QString codec, path, label;
		bool gpu = true;
	};
	QVector<ExportJob> m_queue;
	QPushButton *m_exportBtn = nullptr, *m_cancelBtn = nullptr;
	QProgressBar *m_progress = nullptr;
	QLabel *m_exportInfo = nullptr;
	std::atomic<bool> m_cancel{false};
	bool m_exporting = false;

	// Preview sound.
	struct AudioOut;
	std::unique_ptr<AudioOut> m_audio;
};
