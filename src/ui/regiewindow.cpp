#include "regiewindow.h"
#include "cameraformatdialog.h"
#include "core/camformat.h"
#include "core/camlook.h"
#include "core/facetrack.h"
#include "core/subjecttrack.h"
#include "subjectdialog.h"
#include "clapsyncdialog.h"
#include "hotkeysdialog.h"
#include "core/globalhotkeys.h"
#include "core/cinelut.h"
#include "reperesdialog.h"
#include "welcome.h"
#include "updater.h"
#include <QDesktopServices>
#include <QUrl>
#include "core/edit/editbridge.h"
#include "core/isorecorder.h"
#include "core/replay.h"
#include <functional>
#include <QFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include "i18n.h"
#include "core/engine.h"
#include "core/studio.h"
#include "addsourcedialog.h"
#include "audioconsole.h"
#include "scenedialogs.h"
#include "sceneeditor.h"
#include "sourcesdialog.h"
#include "sourceicon.h"
#include "sourcespanel.h"
#include "phonemonitor.h"
#include "scenecanvas.h"
#include "transitionsdialog.h"
#include "diffusiondialog.h"
#include "verticaldialog.h"
#include "momentsdialog.h"
#include "ptzdialog.h"
#include "core/ptz.h"
#include "guestsdialog.h"
#include "montagedialog.h"
#include "studiomontage.h"
#include "core/guests.h"
#include "aidialogs.h"
#include "facemarkdialog.h"
#include "camerabar.h"
#include "core/camcontrol.h"
#include "core/autodirector.h"
#include "core/transcriber.h"
#include "core/moments.h"
#include "core/appsettings.h"
#include "habillagedialog.h"
#include "modesdialog.h"
#include "multiview.h"
#include "settingsdialog.h"
#include "core/modes.h"
#include <QGuiApplication>
#include <QMenu>
#include <QInputDialog>
#include <QFileDialog>
#include "core/virtualcam.h"
#include "core/sdiout.h"
#include "core/remote.h"
#include "core/remotelink.h"
#include "core/livechat.h"
#include "core/undo.h"
#include "core/scripts.h"
#include "ui/scriptsdialog.h"
#include <QShortcut>
#include <QApplication>
#include "camerascolordialog.h"
#include "ui/chatdialog.h"
#include "ui/qr.h"
#include <QCheckBox>
#include <QDialog>
#include <QGuiApplication>
#include <QClipboard>
#include <QScreen>
#include "core/habillage.h"
#include "core/broadcaster.h"
#include <QMessageBox>
#include <QStyle>
#include "core/audiomixer.h"
#include "shotbar.h"
#include "railbutton.h"
#include "sourcedisplay.h"
#include "theme.h"
#include "vumeter.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QGridLayout>
#include <QGraphicsDropShadowEffect>
#include <QStackedWidget>
#include <QScrollArea>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTime>
#include <QTimer>
#include <QCursor>
#include <QListWidget>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QElapsedTimer>
#include <memory>
#include <QVBoxLayout>

static QLabel *label(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

static QFrame *panel()
{
	auto *f = new QFrame;
	f->setObjectName("panel");
	return f;
}

// A floating capsule: thin light outline and a soft glow around it.
static QFrame *capsule()
{
	auto *f = new QFrame;
	f->setObjectName("capsule");
	auto *glow = new QGraphicsDropShadowEffect(f);
	glow->setColor(QColor(255, 255, 255, 46));
	glow->setBlurRadius(22);
	glow->setOffset(0, 0);
	f->setGraphicsEffect(glow);
	return f;
}

// A cell of a capsule: tiny caps label over its value.
static QWidget *cell(const QString &micro, QWidget *value)
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(2);
	v->addWidget(label(micro, "micro"));
	v->addWidget(value);
	return w;
}

static QFrame *separator()
{
	auto *f = new QFrame;
	f->setObjectName("sep");
	f->setFixedWidth(1);
	return f;
}

RegieWindow::RegieWindow(Engine *engine, Studio *studio, AudioMixer *mixer, Broadcaster *broadcaster,
			 Habillage *habillage, Modes *modes, Vertical *vertical, Moments *moments,
			 Transcriber *transcriber, AutoDirector *director, QWidget *parent)
	: QMainWindow(parent), m_engine(engine), m_studio(studio), m_mixer(mixer), m_broadcaster(broadcaster),
	  m_habillage(habillage), m_modes(modes), m_vertical(vertical), m_moments(moments),
	  m_transcriber(transcriber), m_director(director)
{
	setWindowTitle(T("StudioSpace · Régie"));
	setStyleSheet(theme::styleSheet());
	resize(1600, 960);
	m_ribbon = QPixmap(":/images/icone_principale_ruban.png");

	auto *root = new QWidget;
	root->setObjectName("root");
	auto *outer = new QHBoxLayout(root);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->setSpacing(0);
	outer->addWidget(buildRail());
	auto *mainW = new QWidget;
	auto *v = new QVBoxLayout(mainW);
	v->setContentsMargins(14, 12, 14, 12);
	v->setSpacing(10);
	v->addWidget(buildTopBar());
	// The tools created with the top bar went to the rail; then the theme and the settings.
	m_railTools->addStretch(1);

	// Centre: the programme big, the preview and the cameras beside it,
	// a drawer (habillage, réalisateur auto) that opens between them.
	m_center = new QGridLayout;
	m_center->setSpacing(10);
	m_programW = buildProgram();
	m_previewW = buildPreview();
	m_drawerBox = panel();
	m_drawerBox->setFixedWidth(330);
	auto *dv = new QVBoxLayout(m_drawerBox);
	dv->setContentsMargins(14, 12, 14, 12);
	m_drawer = new QStackedWidget;
	m_drawer->addWidget(buildHabillagePanel());
	m_drawer->addWidget(buildDirectorPanel());
	dv->addWidget(m_drawer);
	m_drawerBox->hide();

	m_bar = new ShotBar(studio);
	auto *bar = m_bar;
	connect(bar, &ShotBar::addRequested, this, [this] { addMenu(nullptr); });
	connect(bar, &ShotBar::sceneEditRequested, this, &RegieWindow::openSceneEditor);
	connect(bar, &ShotBar::sceneTransitionRequested, this, &RegieWindow::openTransitions);
	connect(bar, &ShotBar::composeRequested, this, &RegieWindow::openCompose);
	connect(bar, &ShotBar::frameRequested, this, &RegieWindow::openViewEditor);
	// Sources of the scene clicked (OBS « Sources »), and the 9:16 phone, at the right.
	m_sourcesPanel = new SourcesPanel(studio);
	connect(m_sourcesPanel, &SourcesPanel::placingWanted, this, &RegieWindow::setPlacing);
	connect(m_sourcesPanel, &SourcesPanel::composeWanted, this, &RegieWindow::openSceneEditor);
	connect(m_sourcesPanel, &SourcesPanel::newSourceWanted, this, &RegieWindow::addNewSourceTo);
	connect(m_sourcesPanel, &SourcesPanel::itemSelected, this, [this](obs_sceneitem_t *it) {
		if (m_previewCanvas)
			m_previewCanvas->select(it);
	});
	m_phone = new PhoneMonitor(vertical, broadcaster);
	connect(m_phone, &PhoneMonitor::settingsWanted, this, &RegieWindow::openVertical);
	connect(m_phone, &PhoneMonitor::hideWanted, this, [this] { setPhoneShown(false); });
	m_side = new QWidget;
	auto *sideV = new QVBoxLayout(m_side);
	sideV->setContentsMargins(0, 0, 0, 0);
	sideV->setSpacing(10);
	sideV->addWidget(m_phone, 1);
	sideV->addWidget(m_sourcesPanel, 1);
	m_transCol = buildTransitionColumn();
	connect(studio, &Studio::previewChanged, this, [this] {
		// Another scene in the preview: the mouse placing stops (a camera shot stays a camera shot).
		if (m_previewCanvas)
			setPlacing(false);
	});
	connect(studio, &Studio::shotsChanged, this, [this] {
		rebuildAudio();
		refreshTitles();
	});
	v->addLayout(m_center, 1);
	m_cameraBar = new CameraBar(studio, this);
	v->addWidget(m_cameraBar);
	// Tests and captures: STUDIOSPACE_CAMERA=demo or blackmagic:host links the preview's camera.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERA") && studio->preview() >= 0) {
		const QString spec = qEnvironmentVariable("STUDIOSPACE_CAMERA");
		const int at = spec.indexOf(':');
		camcontrol::setAddress(studio->shots()[studio->preview()].input,
				       {at < 0 ? spec : spec.left(at), at < 0 ? QString() : spec.mid(at + 1)});
		m_cameraBar->follow(studio->preview());
		// STUDIOSPACE_CAMERA_ACTIONS=1: change a few settings and record, to check the commands.
		if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERA_ACTIONS"))
			QTimer::singleShot(4000, this, [studio] {
				if (CameraLink *l = camcontrol::link(studio->shots()[studio->preview()].input)) {
					l->set("iso", 1600);
					l->set("wb", 4300);
					l->set("irisStep", 1);
					l->set("lut", true);
					l->record(true);
				}
			});
	}
	// Captures: STUDIOSPACE_CAMERA_LOOK=<n> puts look n on the preview's camera and opens the LUT menu.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERA_LOOK") && studio->preview() >= 0)
		QTimer::singleShot(5000, this, [this, studio] {
			const auto looks = cinelut::looks();
			const int n = qEnvironmentVariableIntValue("STUDIOSPACE_CAMERA_LOOK");
			if (n >= 0 && n < looks.size())
				camlook::set(studio->shots()[studio->preview()].input, looks[n].id);
			QTimer::singleShot(1500, m_cameraBar, &CameraBar::lutMenu);
		});
	// Captures: STUDIOSPACE_RELIER=1 opens "Relier la caméra" on the preview's camera.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_RELIER") && studio->preview() >= 0)
		QTimer::singleShot(2500, this, [this, studio] { m_cameraBar->configure(studio->preview()); });
	v->addWidget(buildAudioPanel());
	v->addWidget(buildControlBar());
	outer->addWidget(mainW, 1);
	setCentralWidget(root);
	m_bar->setGridStyle(appsettings::get("regie/grille", 0).toInt());
	setView(appsettings::get("regie/vue", 2).toInt());
	// Test: STUDIOSPACE_ICONS=path.png draws every source icon on one sheet.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_ICONS"))
		srcicon::sheet(qEnvironmentVariable("STUDIOSPACE_ICONS"));
	// Test: STUDIOSPACE_FORMATS_TEST=1 (with --demo) names the first two
	// cameras "iPhone" and "Webcam 4K", logs their modes, applies the
	// régie's choice and opens « Qualité de l'image » of one (captures).
	// STUDIOSPACE_FORMATS_OPEN=webcam opens the webcam's instead.
	if (qEnvironmentVariableIntValue("STUDIOSPACE_FORMATS_TEST") == 1)
		QTimer::singleShot(2000, this, [this] {
			const char *names[] = {"iPhone (Caméra de continuité)", "Webcam 4K USB-C"};
			for (int i = 0; i < 2 && i < m_studio->shots().size(); ++i) {
				obs_source_t *src = m_studio->shots()[i].input;
				if (!src)
					continue;
				obs_source_set_name(src, names[i]);
				const auto list = camformat::modes(src);
				fprintf(stderr, "FORMATS %s :\n%s\n", names[i], qPrintable(camformat::describe(list)));
				camformat::applyBest(src);
				const auto c = camformat::chosen(src);
				fprintf(stderr, "FORMATS %s choix regie : %dx%d %s i/s\n", names[i], c.width, c.height,
					qPrintable(camformat::fpsLabel(c.fps)));
				fprintf(stderr, "FORMATS note : %s\n", qPrintable(camformat::note(src, list)));
			}
			const int which = qgetenv("STUDIOSPACE_FORMATS_OPEN") == "webcam" ? 1 : 0;
			if (which < m_studio->shots().size() && m_studio->shots()[which].input) {
				auto *dlg = new CameraFormatDialog(m_studio->shots()[which].input, this);
				dlg->setAttribute(Qt::WA_DeleteOnClose);
				dlg->show();
			}
		});
	// Test: STUDIOSPACE_STRESS=n plays a user for n seconds with real mouse events:
	// clicks on the rows of « Sources de la scène » (eye, lock, sound), drags on the
	// preview picture (move, size, turn), wheel, undo, another scene, cuts.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_STRESS"))
		QTimer::singleShot(3000, this, [this] {
			setView(2);
			for (obs_source_t *src : m_studio->library())
				if (!m_studio->shotShows(m_studio->preview(), src) && m_sourcesPanel->rows().size() < 4)
					m_sourcesPanel->addExisting(src);
			auto *t = new QTimer(this);
			auto *clock = new QElapsedTimer;
			clock->start();
			const qint64 stop = qint64(qEnvironmentVariableIntValue("STUDIOSPACE_STRESS")) * 1000;
			static quint32 seed = 12345;
			auto rnd = [](int n) { seed = seed * 1103515245u + 12345u; return int((seed >> 8) % quint32(std::max(1, n))); };
			connect(t, &QTimer::timeout, this, [this, t, clock, stop, rnd] {
				static int step = 0;
				++step;
				if (clock->elapsed() > stop) {
					fprintf(stderr, "STRESS fini : %d actions, %lld s\n", step, clock->elapsed() / 1000);
					t->stop();
					QCoreApplication::exit(0);
					return;
				}
				const auto send = [](QWidget *w, QEvent::Type type, QPointF at, Qt::MouseButton b, Qt::MouseButtons bs,
						     Qt::KeyboardModifiers mods = Qt::NoModifier) {
					if (!w)
						return;
					QMouseEvent e(type, at, w->mapToGlobal(at), b, bs, mods);
					QApplication::sendEvent(w, &e);
				};
				const auto click = [send](QWidget *w) {
					if (!w || !w->isVisible())
						return;
					const QPointF c(w->width() / 2.0, w->height() / 2.0);
					send(w, QEvent::MouseButtonPress, c, Qt::LeftButton, Qt::LeftButton);
					send(w, QEvent::MouseButtonRelease, c, Qt::LeftButton, Qt::NoButton);
				};
				const int what = rnd(100);
				if (step % 50 == 0)
					fprintf(stderr, "STRESS %d actions, %lld s, sources : %s\n", step, clock->elapsed() / 1000,
						qPrintable(m_sourcesPanel->rows().join(" | ")));
				if (what < 30) {
					// A button of a row (eye, lock, sound), clicked for real.
					QList<QPushButton *> rows;
					for (QPushButton *b : m_sourcesPanel->findChildren<QPushButton *>())
						if (b->objectName().startsWith("row") && b->isVisible())
							rows << b;
					if (!rows.isEmpty())
						click(rows[rnd(int(rows.size()))]);
				} else if (what < 60) {
					if (!m_previewCanvas) {
						setPlacing(true);
						return;
					}
					// A drag on the preview picture: from a random place, a few moves.
					QWidget *c = m_previewCanvas;
					QPointF p(rnd(c->width()), rnd(c->height()));
					const Qt::KeyboardModifiers mods = rnd(4) == 0 ? Qt::ShiftModifier : rnd(4) == 0 ? Qt::AltModifier : Qt::NoModifier;
					send(c, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton, mods);
					for (int k = 0; k < 6; ++k) {
						p += QPointF(rnd(41) - 20, rnd(41) - 20);
						send(c, QEvent::MouseMove, p, Qt::NoButton, Qt::LeftButton, mods);
					}
					send(c, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, mods);
				} else if (what < 66 && m_previewCanvas) {
					QWheelEvent w(QPointF(m_previewCanvas->width() / 2.0, m_previewCanvas->height() / 2.0), QCursor::pos(),
						      QPoint(), QPoint(0, rnd(2) ? 120 : -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
					QApplication::sendEvent(m_previewCanvas, &w);
				} else if (what < 72 && m_previewCanvas) {
					QKeyEvent k(QEvent::KeyPress, Qt::Key_Z, rnd(3) == 0 ? (Qt::ControlModifier | Qt::ShiftModifier) : Qt::ControlModifier);
					QApplication::sendEvent(m_previewCanvas, &k);
				} else if (what < 80) {
					// ▲ ▼ and a row chosen in the list.
					QListWidget *list = m_sourcesPanel->findChild<QListWidget *>();
					if (list && list->count())
						list->setCurrentRow(rnd(list->count()));
					m_sourcesPanel->moveCurrent(rnd(4));
				} else if (what < 84) {
					const int k = rnd(6);
					if (k == 0 && m_previewCanvas) {
						QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
						QApplication::sendEvent(m_previewCanvas, &del);
					} else if (k == 1) {
						for (QPushButton *b : m_sourcesPanel->findChildren<QPushButton *>())
							if (b->text() == QStringLiteral("－") && b->isEnabled())
								click(b);
					} else if (k <= 3 && !m_studio->library().isEmpty()) {
						m_sourcesPanel->addExisting(m_studio->library()[rnd(int(m_studio->library().size()))]);
					} else if (k == 4) {
						const QVector<int> nest = m_studio->nestableScenes(m_studio->preview());
						if (!nest.isEmpty())
							m_studio->addSceneToScene(m_studio->preview(), nest[rnd(int(nest.size()))]);
					} else if (m_studio->shots().size() < 14) {
						m_studio->duplicateScene(m_studio->preview());
					}
				} else if (what < 88) {
					m_studio->setPreview(rnd(int(m_studio->shots().size())));
				} else if (what < 92) {
					m_studio->cut();
				} else if (what < 96) {
					setPlacing(!m_previewCanvas);
				} else {
					// Double click: fills the picture, again = back.
					if (m_previewCanvas) {
						const QPointF p(rnd(m_previewCanvas->width()), rnd(m_previewCanvas->height()));
						send(m_previewCanvas, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
						send(m_previewCanvas, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
						send(m_previewCanvas, QEvent::MouseButtonDblClick, p, Qt::LeftButton, Qt::LeftButton);
						send(m_previewCanvas, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
					}
				}
			});
			t->start(qEnvironmentVariableIntValue("STUDIOSPACE_STRESS_MS") > 0 ? qEnvironmentVariableIntValue("STUDIOSPACE_STRESS_MS") : 40);
		});
	// Test: STUDIOSPACE_SOURCES_TEST=1 works the « Sources de la scène » panel and logs it;
	// =2 also turns the mouse placing on the preview on (captures).
	if (qEnvironmentVariableIsSet("STUDIOSPACE_SOURCES_TEST"))
		QTimer::singleShot(2500, this, [this] {
			const int mode = qEnvironmentVariableIntValue("STUDIOSPACE_SOURCES_TEST");
			const auto log = [this](const char *what) {
				fprintf(stderr, "SOURCES %s : %s\n", what, qPrintable(m_sourcesPanel->rows().join(" | ")));
			};
			log("depart");
			// Reuse two sources already made (the cameras of other scenes).
			int added = 0;
			for (obs_source_t *src : m_studio->library()) {
				if (added == 2)
					break;
				if (m_studio->shotShows(m_studio->preview(), src))
					continue;
				m_sourcesPanel->addExisting(src);
				++added;
			}
			log("ajout de 2 sources existantes");
			m_sourcesPanel->moveCurrent(3);
			log("la choisie tout derriere");
			m_sourcesPanel->moveCurrent(1);
			log("la choisie monte");
			if (obs_sceneitem_t *it = m_sourcesPanel->current()) {
				m_sourcesPanel->toggleVisible(it);
				log("cachee");
				m_sourcesPanel->toggleVisible(it);
				m_sourcesPanel->toggleLocked(it);
				log("affichee et verrouillee");
			}
			fprintf(stderr, "SOURCES scenes qui utilisent la 1re : %d\n",
				m_studio->library().isEmpty() ? 0 : m_studio->scenesUsing(m_studio->library().first()));
			// Sound of a network camera: off, on, off again.
			if (AudioMixer *mx = AudioMixer::instance()) {
				obs_data_t *d = obs_data_create();
				obs_data_set_bool(d, "is_local_file", false);
				obs_data_set_string(d, "input", "rtsp://192.0.2.1/test");
				obs_source_t *cam = obs_source_create("ffmpeg_source", "Caméra IP test", d, nullptr);
				obs_data_release(d);
				if (cam) {
					const bool a = mx->cameraSoundOn(cam);
					mx->setCameraSound(cam, false);
					const bool b = mx->cameraSoundOn(cam);
					mx->setCameraSound(cam, true);
					const bool c = mx->cameraSoundOn(cam);
					mx->setCameraSound(cam, false);
					fprintf(stderr, "SOURCES son camera IP : %s depart, %s, %s, %s ; icone %s\n", a ? "allume" : "eteint",
						b ? "allume" : "eteint", c ? "allume" : "eteint",
						mx->cameraSoundOn(cam) ? "allume" : "eteint", qPrintable(srcicon::key(cam)));
					obs_source_release(cam);
				}
			}
			if (mode == 2)
				setPlacing(true);
		});
	// Captures: STUDIOSPACE_TIROIR=0|1 opens a drawer at start.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_TIROIR"))
		showDrawer(qEnvironmentVariableIntValue("STUDIOSPACE_TIROIR"));
	m_subjects = new SubjectTracker(m_studio, m_engine, this);
	if (!m_faceTrack)
		m_faceTrack = new FaceTracker(m_studio, m_director, m_engine, this);
	m_modes->setTrackers(m_faceTrack, m_subjects);
	connect(GlobalHotkeys::instance(), &GlobalHotkeys::activated, this, &RegieWindow::onGlobalKey);
	hotkeys::apply();
	// Test: STUDIOSPACE_RACCOURCIS=1 turns them on and logs each one received.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_RACCOURCIS")) {
		hotkeys::setEnabled(true);
		fprintf(stderr, "RACCOURCIS refusés : %d\n", int(hotkeys::apply().size()));
		if (qEnvironmentVariableIntValue("STUDIOSPACE_RACCOURCIS") == 2)
			QTimer::singleShot(2500, this, [this] { (new HotkeysDialog(this))->show(); });
		if (qEnvironmentVariableIntValue("STUDIOSPACE_RACCOURCIS") == 3)
			QTimer::singleShot(2500, this, [this] {
				auto *c = new ClapSyncDialog(m_studio, m_mixer, m_engine, this);
				c->show();
			});
		connect(GlobalHotkeys::instance(), &GlobalHotkeys::activated, this, [this](int id) {
			QTimer::singleShot(50, this, [this, id] {
				fprintf(stderr, "RACCOURCI %d → aperçu %d, suivi %d\n", id, m_studio->preview(), m_subjects->enabled());
			});
		});
	}
	// Test: STUDIOSPACE_SUIVI=1 makes a follow shot, chooses face 0, moves the
	// frame away and logs how it comes back; =2 also draws a zone and opens
	// the dialog for captures.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_SUIVI"))
		QTimer::singleShot(2500, this, [this] {
			const int mode = qEnvironmentVariableIntValue("STUDIOSPACE_SUIVI");
			auto *dlg = new SubjectDialog(m_studio, m_engine, m_subjects, this);
			dlg->show();
			QTimer::singleShot(700, this, [this, dlg, mode] {
				const int idx = m_subjects->createShot(0);
				dlg->selectShot(idx);
				const bool ok = dlg->lockFace(mode == 2 ? 1 : 0);
				if (mode == 2) {
					dlg->setZone(QRectF(0.2, 0.1, 0.78, 0.85));
					auto f = m_subjects->follow(m_studio->shots()[idx].name);
					f.framing = SubjectTracker::Medium;
					m_subjects->setFollow(m_studio->shots()[idx].name, f);
				}
				auto view = [this, idx] {
					const Shot &s = m_studio->shots()[idx];
					return QString("%1 %2,%3 zoom %4").arg(s.name).arg(s.layout.cx, 0, 'f', 3)
						.arg(s.layout.cy, 0, 'f', 3).arg(s.layout.zoom, 0, 'f', 2);
				};
				fprintf(stderr, "SUJET verrou %d : %s\n", ok, qPrintable(view()));
				if (mode == 3) { // modes: the church mode turns person following on, waist up
					connect(m_modes, &Modes::aiApplied, this, [](const QString &t) { fprintf(stderr, "SUJET mode : %s\n", qPrintable(t)); });
					for (const QString id : {"live", "studio", "eglise"})
						for (int k = 0; k < m_modes->list().size(); ++k)
							if (m_modes->list()[k].id == id) {
								m_modes->apply(k);
								const auto f = m_subjects->follow(m_studio->shots()[idx].name);
								fprintf(stderr, "SUJET après %s : personne %d visages %d cadrage %d\n", qPrintable(id),
									m_subjects->enabled(), m_faceTrack->enabled(), f.framing);
							}
					return;
				}
				if (mode == 1)
					m_studio->followView(idx, 0.2, 0.8, 1.2);
				fprintf(stderr, "SUJET decale : %s\n", qPrintable(view()));
				for (int k = 1; k <= 12; ++k)
					QTimer::singleShot(k * 300, this, [this, k, view] {
						const int n = m_subjects->step();
						fprintf(stderr, "SUJET pas %d (%d) : %s\n", k, n, qPrintable(view()));
					});
			});
		});
	// Captures: STUDIOSPACE_VISAGES=out.png shows the face dialog with two faces marked.
	if (qEnvironmentVariableIsSet("STUDIOSPACE_VISAGES"))
		QTimer::singleShot(2500, this, [this] {
			auto *dlg = new FaceMarkDialog(m_studio, m_director, m_mixer, m_engine, this);
			if (qEnvironmentVariableIntValue("STUDIOSPACE_VISAGES") == 4) { // tracking test
				QTimer::singleShot(800, this, [this, dlg] {
					dlg->findFaces();
					dlg->apply();
					dlg->close();
					if (!m_faceTrack)
						m_faceTrack = new FaceTracker(m_studio, m_director, m_engine, this);
					auto views = [this] {
						QStringList l;
						for (const Shot &s : m_studio->shots())
							if (s.layout.zoom > 1.01)
								l << QString("%1 %2,%3").arg(s.name).arg(s.layout.cx, 0, 'f', 3).arg(s.layout.cy, 0, 'f', 3);
						return l.join(" | ");
					};
					fprintf(stderr, "SUIVI depart : %s\n", qPrintable(views()));
					for (int i = 0; i < m_studio->shots().size(); ++i) {
						const Shot &s = m_studio->shots()[i];
						if (s.layout.zoom > 1.01)
							m_studio->followView(i, s.layout.cx + 0.08, s.layout.cy - 0.05);
					}
					fprintf(stderr, "SUIVI decale : %s\n", qPrintable(views()));
					for (int k = 1; k <= 8; ++k)
						QTimer::singleShot(k * 500, this, [this, k, views] {
							const int n = m_faceTrack->step();
							fprintf(stderr, "SUIVI pas %d (%d bougent) : %s\n", k, n, qPrintable(views()));
						});
				});
			} else if (qEnvironmentVariableIntValue("STUDIOSPACE_VISAGES") == 3) { // automatic search
				QTimer::singleShot(800, dlg, [dlg] { fprintf(stderr, "VISAGES TROUVES %d\n", dlg->findFaces()); });
			} else {
				dlg->addMark(0.06, 0.30);
				dlg->addMark(0.74, 0.40);
			}
			dlg->show();
			if (qEnvironmentVariableIntValue("STUDIOSPACE_VISAGES") == 2)
				QTimer::singleShot(1500, this, [this, dlg] {
					const int n = dlg->apply();
					dlg->close();
					QStringList names;
					for (const Shot &s : m_studio->shots())
						names << QString("%1(zoom %2)").arg(s.name).arg(s.layout.zoom, 0, 'f', 1);
					fprintf(stderr, "VISAGES %d faits ; plans : %s ; large=%s ; voix=%d\n", n,
						qPrintable(names.join(", ")), qPrintable(m_director->rules().wideShot),
						int(m_director->rules().voiceShot.size()));
					for (int i = 0; i < m_studio->shots().size(); ++i)
						if (m_studio->shots()[i].name == "Entrée 2")
							m_studio->setPreview(i);
				});
		});

	connect(studio, &Studio::previewChanged, this, &RegieWindow::refreshTitles);
	// A PTZ shot put in preview: its camera goes to the shot's position,
	// unless that camera is on air right now.
	connect(studio, &Studio::previewChanged, this, [this](int i) {
		if (i < 0 || i >= m_studio->shots().size())
			return;
		const Shot &s = m_studio->shots()[i];
		const int preset = Ptz::shotPreset(s.input, s.name);
		if (preset < 0 || !Ptz::controllable(s.input) || m_studio->onProgram(s.input))
			return;
		if (!m_shotPtz)
			m_shotPtz = new Ptz(this);
		m_shotPtz->setCamera(s.input);
		m_shotPtz->preset(preset, false);
	});
	connect(studio, &Studio::programChanged, this, [this] {
		refreshTitles();
		for (QSlider *t : {m_tbar, m_tbar2}) {
			const QSignalBlocker b(t);
			t->setValue(0);
		}
	});
	connect(studio, &Studio::markerAdded, this, [this](const Marker &m) {
		const QString t = QTime(0, 0).addMSecs(int(m.msFromStart)).toString("hh:mm:ss");
		m_markerInfo->setText(QString(T("%1 à %2 · %3 repère(s)"))
					      .arg(m.kind == Marker::Highlight ? T("Moment fort")
						   : m.kind == Marker::Cut     ? T("À couper")
									       : m.title,
						   t)
					      .arg(m_studio->markers().size()));
	});
	const auto countMoments = [this] {
		m_momentsButton->setText(m_moments->list().isEmpty() ? T("Extraits")
								    : QString(T("Extraits (%1)")).arg(m_moments->list().size()));
	};
	connect(m_moments, &Moments::changed, this, countMoments);
	countMoments();
	connect(m_broadcaster, &Broadcaster::momentFileSaved, this, [this](const QString &, bool vertical) {
		if (!vertical)
			collectLines();
		if (!vertical && !m_moments->list().isEmpty())
			m_markerInfo->setText(QString(T("★ « %1 » est prêt à poster (touche Q)."))
						      .arg(m_moments->list().first().title));
	});
	connect(m_director, &AutoDirector::decided, this, [this](const QString &why) { m_directorInfo->setText(why); });
	connect(m_director, &AutoDirector::stateChanged, this, [this] {
		const QSignalBlocker b(m_directorToggle);
		m_directorToggle->setChecked(m_director->enabled());
	});
	connect(m_transcriber, &Transcriber::partial, this, [this](const QString &t) { showSubtitle(t, false); });
	connect(m_transcriber, &Transcriber::line, this, [this](const QString &t) {
		showSubtitle(t, true);
		// Kept a few minutes, for the subtitles of the clips.
		const qint64 now = m_studio->sessionMs();
		m_spoken.push_back({now, t.simplified()});
		while (!m_spoken.isEmpty() && now - m_spoken.first().first > 240000)
			m_spoken.removeFirst();
		if (m_transcriber->captions())
			m_broadcaster->sendCaption(t); // CC on the platforms
	});
	// Each camera in its own file while recording (multicam editing).
	m_iso = new IsoRecorder(studio, m_broadcaster, this);
	m_replay = new Replay(studio, m_broadcaster, m_iso, this);
	if (m_replayButton)
		connect(m_replay, &Replay::changed, m_replayButton, [this] {
			m_replayButton->setText(m_replay->playing() ? T("⟲  Retour au direct") : T("⟲  Ralenti"));
		});
	connect(m_broadcaster, &Broadcaster::stateChanged, this, [this] {
		// While recording, the subtitles also go to an .srt next to the video.
		QString srt;
		if (m_broadcaster->recording()) {
			srt = m_broadcaster->lastRecording();
			srt.replace(".mkv", ".srt");
		}
		static QString current;
		if (srt != current) {
			current = srt;
			m_transcriber->setSrtFile(srt);
		}
		// Markers of the recording, for the editing studio.
		const QString file = m_broadcaster->recording() ? m_broadcaster->lastRecording() : QString();
		if (file != m_recFile) {
			if (!m_recFile.isEmpty())
				writeMarkers();
			m_recFile = file;
			// When the file started (a little before this signal).
			m_recStartMs = m_studio->sessionMs() - m_broadcaster->recordMs();
		}
	});
	connect(studio, &Studio::markerAdded, this, [this] {
		if (!m_recFile.isEmpty())
			writeMarkers();
	});
	connect(studio, &Studio::markersChanged, this, [this] {
		if (!m_recFile.isEmpty())
			writeMarkers();
	});
	refreshTitles();
	auto *applause = new QTimer(this);
	connect(applause, &QTimer::timeout, this, &RegieWindow::detectApplause);
	applause->start(100);

	connect(studio, &Studio::transitionChanged, this, [this] {
		for (const auto &kb : m_kindButtons)
			kb.second->setChecked(kb.first == m_studio->transitionId());
		m_durSlider->blockSignals(true);
		m_durSlider->setValue(m_studio->durationMs() / 100);
		m_durSlider->blockSignals(false);
		m_durLabel->setText(QString("%1 s").arg(m_studio->durationMs() / 1000.0, 0, 'f', 1));
		refreshTransitionColumn();
	});
	connect(m_modes, &Modes::currentChanged, this, [this] {
		refreshMode();
		applyScreens();
	});
	connect(m_modes, &Modes::changed, this, &RegieWindow::refreshMode);
	connect(m_modes, &Modes::aiApplied, this, [this](const QString &summary) {
		if (m_modes->current().subtitles)
			m_subtitlesOnAir = true;
		m_directorInfo->setText(T("Mode ") + T(m_modes->current().name) + " : " + summary);
	});
	refreshMode();
	QTimer::singleShot(0, this, &RegieWindow::applyScreens);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &RegieWindow::refreshStatus);
	timer->start(1000);
	refreshStatus();
}

void RegieWindow::paintEvent(QPaintEvent *)
{
	// Night background with the StudioSpace ribbon, very faint, behind everything.
	QPainter p(this);
	p.fillRect(rect(), theme::Night);
	if (!m_ribbon.isNull() && theme::variant() == "bleu") {
		p.setOpacity(0.05);
		const int h = int(height() * 1.1);
		const QPixmap r = m_ribbon.scaledToHeight(h, Qt::SmoothTransformation);
		p.drawPixmap(width() - r.width() + r.width() / 5, -h / 12, r);
	}
}

QWidget *RegieWindow::buildTopBar()
{
	auto *top = capsule();
	auto *h = new QHBoxLayout(top);
	h->setContentsMargins(14, 7, 14, 7);
	h->setSpacing(14);

	auto *logo = new QLabel;
	logo->setPixmap(QPixmap(":/images/logo_bleu_texteblanc_capsule.png")
				.scaledToHeight(26, Qt::SmoothTransformation));
	h->addWidget(logo);
	h->addWidget(separator());
	h->addWidget(cell(T("ÉMISSION"), label(T("Nouvelle émission"), "value")));
	h->addWidget(separator());
	m_modeButton = new QPushButton;
	m_modeButton->setObjectName("modeChip");
	m_modeButton->setCursor(Qt::PointingHandCursor);
	connect(m_modeButton, &QPushButton::clicked, this, [this] {
		QMenu menu(this);
		const auto &list = m_modes->list();
		for (int i = 0; i < list.size(); ++i) {
			QAction *a = menu.addAction(T(list[i].name), this, [this, i] { m_modes->apply(i); });
			a->setCheckable(true);
			a->setChecked(i == m_modes->currentIndex());
			a->setToolTip(T(list[i].description));
		}
		menu.addSeparator();
		menu.addAction(T("Gérer les modes…  (O)"), this, &RegieWindow::openModes);
		menu.exec(m_modeButton->mapToGlobal(QPoint(0, m_modeButton->height() + 4)));
	});
	h->addWidget(cell(T("MODE"), m_modeButton));
	h->addWidget(separator());
	m_markerInfo = label(T("Aucun repère pour l'instant"), "muted");
	h->addWidget(cell(T("REPÈRES"), m_markerInfo), 1);
	auto *mv = railButton(QStringLiteral("⧉"), T("MULTIVIEW"), T("Tous les plans à la fois, sur cet écran ou un 2e écran (touche W)."));
	connect(mv, &QPushButton::clicked, this, &RegieWindow::toggleMultiview);
	// Shown when a newer version is published: one click downloads and installs it.
	auto *update = new QPushButton(T("Nouvelle version"));
	update->setObjectName("modeChip");
	update->setStyleSheet("QPushButton { background: #1A5BFF; color: white; }");
	update->setCursor(Qt::PointingHandCursor);
	update->hide();
	h->addWidget(update, 0, Qt::AlignVCenter);
	auto latest = std::make_shared<updates::Release>();
	auto busy = [this] { return m_broadcaster->recording() || m_broadcaster->streaming(); };
	connect(update, &QPushButton::clicked, this, [this, latest, busy] { updates::showDialog(this, *latest, busy); });
	// Checked 8 s after opening, then every 3 hours while the régie stays open.
	auto lookup = [this, update, latest, busy] {
		updates::check(update, [this, update, latest, busy](const updates::Release &r) {
			*latest = r;
			update->setText(T("Nouvelle version"));
			update->setToolTip(QString(T("Une version plus récente est disponible (%1). Cliquez pour l'installer."))
						   .arg(r.date));
			update->show();
			// The window opens by itself once per new build, never during a live or a recording.
			if (!busy() && appsettings::get("mise-a-jour/proposee").toString() != r.build) {
				appsettings::set("mise-a-jour/proposee", r.build);
				updates::showDialog(this, r, busy);
			}
		});
	};
	QTimer::singleShot(8000, update, lookup);
	auto *again = new QTimer(update);
	again->setInterval(3 * 60 * 60 * 1000);
	connect(again, &QTimer::timeout, update, lookup);
	again->start();

	m_recChip = new QPushButton(T("●  REC  00:00:00"));
	m_recChip->setObjectName("recChip");
	m_recChip->setProperty("off", true);
	m_recChip->setCursor(Qt::PointingHandCursor);
	m_recChip->setToolTip(T("Démarrer / arrêter l'enregistrement (touche R)"));
	connect(m_recChip, &QPushButton::clicked, this, &RegieWindow::toggleRecording);
	m_liveChip = new QPushButton(T("●  EN DIRECT  00:00:00"));
	m_liveChip->setObjectName("liveChip");
	m_liveChip->setProperty("off", true);
	m_liveChip->setCursor(Qt::PointingHandCursor);
	m_liveChip->setToolTip(T("Diffusion sur YouTube, Facebook, Instagram, TikTok… (touche D)"));
	connect(m_liveChip, &QPushButton::clicked, this, &RegieWindow::openDiffusion);
	h->addWidget(separator());
	h->addWidget(cell(T("ENREGISTREMENT"), m_recChip));
	h->addWidget(cell(T("DIRECT"), m_liveChip));
	auto *vertical = railButton(QStringLiteral("▯"), T("9:16"), T("Format vertical pour TikTok, Reels et Shorts, en même temps que le 16:9."));
	connect(vertical, &QPushButton::clicked, this, &RegieWindow::openVertical);
	auto *ptz = railButton(QStringLiteral("◎"), T("PTZ"), T("Déplacer et zoomer les caméras motorisées, positions mémorisées (touche P)."));
	connect(ptz, &QPushButton::clicked, this, &RegieWindow::openPtz);
	auto *colours = railButton(QStringLiteral("❁"), T("COULEUR"), T("Régler la couleur et l'ambiance de toutes les caméras d'un coup, en direct (touche Y)."));
	connect(colours, &QPushButton::clicked, this, &RegieWindow::openCamerasColor);
	auto *guestsChip = railButton(QStringLiteral("◉"), T("INVITÉS"), T("Invités à distance : un lien, ils arrivent depuis leur navigateur (touche I)."));
	connect(guestsChip, &QPushButton::clicked, this, &RegieWindow::openGuests);
	auto *montage = railButton(QStringLiteral("✂"), T("MONTAGE"), T("Studio de montage : couper, étalonner, exporter un enregistrement (touche F)."));
	connect(montage, &QPushButton::clicked, this, &RegieWindow::openMontage);
	// The programme as a webcam for Zoom, Teams, Meet…
	auto *vcam = railButton(QStringLiteral("▣"), T("WEBCAM"), T("Le programme devient une webcam dans Zoom, Teams, Meet ou WhatsApp."));
	vcam->setCheckable(true);
	connect(vcam, &QPushButton::clicked, this, [this, vcam](bool on) {
		if (!on) {
			virtualcam::stop();
			return;
		}
		QString why;
		if (!virtualcam::start(&why)) {
			vcam->setChecked(false);
			QMessageBox::information(this, T("Caméra virtuelle"), why);
			return;
		}
		QMessageBox::information(this, T("Caméra virtuelle"),
					 T("C'est parti. Dans Zoom, Teams ou Meet, choisissez la caméra « OBS Virtual Camera » : "
					   "c'est le programme de StudioSpace."));
	});
	// The programme out of a Blackmagic card (SDI / HDMI).
	auto *sdi = railButton(QStringLiteral("⇥"), T("SDI"), T("Le programme sort par une carte Blackmagic : grand écran, mélangeur, régie TV."));
	sdi->setCheckable(true);
	connect(sdi, &QPushButton::clicked, this, [this, sdi](bool on) {
		if (!on) {
			sdiout::stop();
			sdi->setToolTip(T("Le programme sort par une carte Blackmagic : grand écran, mélangeur, régie TV."));
			return;
		}
		sdi->setChecked(false);
		QString why;
		if (!sdiout::available(&why)) {
			QMessageBox::information(this, T("Sortie SDI"), why);
			return;
		}
		const auto list = sdiout::devices();
		QString hash = list.first().hash, name = list.first().name;
		if (list.size() > 1) {
			QMenu menu(this);
			for (const auto &d : list)
				menu.addAction(d.name)->setData(d.hash);
			QAction *a = menu.exec(sdi->mapToGlobal(QPoint(0, sdi->height())));
			if (!a)
				return;
			hash = a->data().toString();
			name = a->text();
		}
		if (!sdiout::start(hash, &why)) {
			QMessageBox::information(this, T("Sortie SDI"), why);
			return;
		}
		sdi->setChecked(true);
		sdi->setToolTip(T("Sortie SDI · ") + name);
	});
	// Annuler / rétablir, also inside the régie's dialogs (text fields keep
	// their own Ctrl+Z while they have the focus).
	m_undo = new UndoStack(this);
	m_studio->setUndo(m_undo);
	m_habillage->setUndo(m_undo);
	auto *undoKey = new QShortcut(QKeySequence::Undo, this);
	undoKey->setContext(Qt::ApplicationShortcut);
	connect(undoKey, &QShortcut::activated, m_undo, &UndoStack::undo);
	auto *redoKey = new QShortcut(QKeySequence::Redo, this);
	redoKey->setContext(Qt::ApplicationShortcut);
	connect(redoKey, &QShortcut::activated, m_undo, &UndoStack::redo);
	auto *redoKey2 = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), this);
	redoKey2->setContext(Qt::ApplicationShortcut);
	connect(redoKey2, &QShortcut::activated, m_undo, &UndoStack::redo);
	auto *undoBtn = new QPushButton(QStringLiteral("↶"));
	undoBtn->setObjectName("topChip");
	undoBtn->setCursor(Qt::PointingHandCursor);
	undoBtn->setEnabled(false);
	connect(undoBtn, &QPushButton::clicked, m_undo, &UndoStack::undo);
	auto *redoBtn = new QPushButton(QStringLiteral("↷"));
	redoBtn->setObjectName("topChip");
	redoBtn->setCursor(Qt::PointingHandCursor);
	redoBtn->setEnabled(false);
	connect(redoBtn, &QPushButton::clicked, m_undo, &UndoStack::redo);
	connect(m_undo, &UndoStack::changed, this, [this, undoBtn, redoBtn] {
		undoBtn->setEnabled(m_undo->canUndo());
		redoBtn->setEnabled(m_undo->canRedo());
		undoBtn->setToolTip(m_undo->canUndo() ? T("Annuler : ") + m_undo->undoLabel() + "  (Ctrl+Z)" : T("Rien à annuler"));
		redoBtn->setToolTip(m_undo->canRedo() ? T("Rétablir : ") + m_undo->redoLabel() + "  (Ctrl+Maj+Z)"
						      : T("Rien à rétablir"));
	});
	h->addWidget(separator());
	h->addWidget(undoBtn, 0, Qt::AlignVCenter);
	h->addWidget(redoBtn, 0, Qt::AlignVCenter);
	m_remote = new Remote(m_studio, m_habillage, m_broadcaster, this);
	m_remote->setEngine(m_engine);
	m_remote->setMixer(m_mixer);
	m_remote->setDirector(m_director);
	auto *remote = railButton(QStringLiteral("▤"), T("TÉLÉCOM."), T("Piloter la régie depuis un téléphone, une tablette ou un Stream Deck (touche T)."));
	connect(remote, &QPushButton::clicked, this, &RegieWindow::openRemote);
	m_scripts = new ScriptHost(m_studio, m_habillage, m_broadcaster, this);
	auto *scripts = railButton(QStringLiteral("⌘"), T("SCRIPTS"), T("Automatiser la régie : compte à rebours, tour des caméras… (touche J)."));
	connect(scripts, &QPushButton::clicked, this, &RegieWindow::openScripts);
	m_chat = new LiveChat(this);
	auto *chat = railButton(QStringLiteral("❝"), T("CHAT"), T("Les commentaires YouTube et Facebook du direct, et les afficher à l'écran (touche L)."));
	connect(chat, &QPushButton::clicked, this, &RegieWindow::openChat);
	connect(m_chat, &LiveChat::changed, chat, [this, chat] {
		chat->setText(QStringLiteral("❝\n") + (m_chat->running() ? QString(T("CHAT · %1")).arg(m_chat->messages().size()) : T("CHAT")));
	});
	if (GuestHub *hub = GuestHub::instance())
		connect(hub, &GuestHub::changed, guestsChip, [guestsChip, hub] {
			int on = 0;
			for (const auto &g : hub->guests())
				on += g.state == GuestHub::Connected;
			guestsChip->setText(QStringLiteral("◉\n") + (on ? QString(T("INVITÉS · %1")).arg(on) : T("INVITÉS")));
		});
	h->addWidget(separator());
	m_engineChip = label("", "value");
	m_engineChip->setToolTip(T("Temps de calcul d'une image par le moteur."));
	m_diskChip = label("", "value");
	m_clockChip = label("", "valueBig");
	h->addWidget(cell(T("MOTEUR"), m_engineChip));
	h->addWidget(cell(T("DISQUE"), m_diskChip));
	h->addWidget(cell(T("HEURE"), m_clockChip));
	return top;
}

QWidget *RegieWindow::buildProgram()
{
	auto *f = new QFrame;
	f->setObjectName("programFrame");
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(10, 10, 10, 10);
	v->setSpacing(8);
	v->setContentsMargins(6, 6, 6, 6);
	auto *head = new QHBoxLayout;
	head->addWidget(label(T("●  PROGRAMME"), "programBadge"));
	head->addStretch();
	m_programInfo = label("", "infoTag");
	head->addWidget(m_programInfo);
	v->addLayout(head);
	auto *display = new SourceDisplay;
	display->showProgram();
	v->addWidget(display, 1);
	auto *foot = new QHBoxLayout;
	m_programName = label("", "shotName");
	m_programSub = label("", "muted");
	foot->addWidget(m_programName);
	foot->addSpacing(8);
	foot->addWidget(m_programSub);
	foot->addStretch();
	v->addLayout(foot);
	return f;
}

QWidget *RegieWindow::buildPreview()
{
	auto *f = new QFrame;
	f->setObjectName("previewFrame");
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(8, 8, 8, 8);
	v->setSpacing(6);
	auto *head = new QHBoxLayout;
	head->addWidget(label(T("APERÇU"), "previewBadge"));
	head->addStretch();
	m_placeBtn = new QPushButton(T("✥  Déplacer les sources"));
	m_placeBtn->setObjectName("pill");
	m_placeBtn->setCheckable(true);
	m_placeBtn->setCursor(Qt::PointingHandCursor);
	m_placeBtn->setToolTip(T("Glissez les sources sur l'image de l'aperçu : déplacer, agrandir (coins), tourner (poignée ronde). "
				 "Molette = taille, flèches = petit pas."));
	m_placeBtn->setFocusPolicy(Qt::NoFocus);
	connect(m_placeBtn, &QPushButton::toggled, this, &RegieWindow::setPlacing);
	head->addWidget(m_placeBtn);
	v->addLayout(head);
	m_previewDisplay = new SourceDisplay;
	m_previewStack = new QStackedWidget;
	m_previewStack->addWidget(m_previewDisplay);
	v->addWidget(m_previewStack, 1);
	auto *foot = new QHBoxLayout;
	m_previewName = label("", "shotName");
	m_previewSub = label("", "muted");
	foot->addWidget(m_previewName);
	foot->addSpacing(6);
	foot->addWidget(m_previewSub);
	foot->addStretch();
	v->addLayout(foot);
	return f;
}

QWidget *RegieWindow::buildRail()
{
	auto *rail = new QFrame;
	rail->setObjectName("rail");
	rail->setFixedWidth(72);
	auto *outer = new QVBoxLayout(rail);
	outer->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *inner = new QWidget;
	m_railTools = new QVBoxLayout(inner);
	m_railTools->setContentsMargins(8, 12, 8, 12);
	m_railTools->setSpacing(4);
	m_railTools->setAlignment(Qt::AlignHCenter);
	scroll->setWidget(inner);
	outer->addWidget(scroll, 1);

	// Views of the centre, as on a camera monitor.
	auto *views = new QButtonGroup(rail);
	const QList<std::tuple<QString, QString, QString>> list{
		{QStringLiteral("▢"), T("UNE"), T("Le programme seul, en grand.")},
		{QStringLiteral("▦"), T("GRILLE"), T("Toutes les caméras de la même taille, l'écran 9:16 et les sources de la scène à droite.")},
		{QStringLiteral("◧"), T("RÉAL."), T("L'aperçu, les transitions et le programme côte à côte, les scènes dessous, l'écran 9:16 et les sources de la scène à droite.")}};
	for (int i = 0; i < list.size(); ++i) {
		QPushButton *b = railButton(std::get<0>(list[i]), std::get<1>(list[i]), std::get<2>(list[i]));
		b->setCheckable(true);
		views->addButton(b);
		if (i == 1) { // GRILLE: clicked again, or right-click, chooses the arrangement
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(b, &QWidget::customContextMenuRequested, this, [this, b] { chooseGrid(b); });
			connect(b, &QPushButton::clicked, this, [this, b] {
				if (m_view == 1)
					chooseGrid(b);
				setView(1);
			});
			b->setToolTip(T("Toutes les caméras. Cliquez encore pour choisir la grille : égale, rangées de 3, une grande et les autres dessous."));
		} else {
			connect(b, &QPushButton::clicked, this, [this, i] { setView(i); });
		}
		m_viewButtons << b;
	}
	auto *line = new QFrame;
	line->setObjectName("sep");
	line->setFixedHeight(1);
	line->setMinimumWidth(40);
	line->setMaximumWidth(16777215);
	line->setStyleSheet("min-width:40px; max-width:56px;");
	m_railTools->addSpacing(4);
	m_railTools->addWidget(line, 0, Qt::AlignHCenter);
	m_railTools->addSpacing(4);
	m_habBtn = railButton(QStringLiteral("✦"), T("HABILLAGE"), T("Noms, versets, bandeaux, logo : un clic à l'antenne."));
	m_habBtn->setCheckable(true);
	connect(m_habBtn, &QPushButton::clicked, this, [this](bool on) { showDrawer(on ? 0 : -1); });
	m_dirBtn = railButton(QStringLiteral("◈"), T("RÉAL. AUTO"), T("Réalisateur automatique et sous-titres."));
	m_dirBtn->setCheckable(true);
	connect(m_dirBtn, &QPushButton::clicked, this, [this](bool on) { showDrawer(on ? 1 : -1); });
	auto *add = railButton(QStringLiteral("＋"), T("SOURCES"), T("Toutes les sources : caméras, téléphones, vidéos, photos, liens… (Maj + A)"));
	connect(add, &QPushButton::clicked, this, &RegieWindow::openSources);
	auto *scenes = railButton(QStringLiteral("▦"), T("SCÈNE"), T("Composer la scène en aperçu à la souris : plusieurs sources, calques, cadres (touche Q)"));
	connect(scenes, &QPushButton::clicked, this, [this] { openSceneEditor(m_studio->preview()); });
	auto *trans = railButton(QStringLiteral("⇄"), T("TRANSITIONS"), T("Toutes les transitions avec leur aperçu"));
	connect(trans, &QPushButton::clicked, this, [this] { openTransitions(-1); });

	// Bottom of the rail: theme and settings.
	auto *bottom = new QVBoxLayout;
	bottom->setContentsMargins(8, 6, 8, 12);
	bottom->setSpacing(4);
	auto *themeBtn = new RailButton(QStringLiteral("◐\n") + T("THÈME"));
	themeBtn->setToolTip(T("Noir ou bleu"));
	connect(themeBtn, &QPushButton::clicked, this, &RegieWindow::toggleTheme);
	auto *settings = new RailButton(QStringLiteral("⚙\n") + T("RÉGLAGES"));
	settings->setToolTip(T("Langue, format de l'image, téléphones, raccourcis (touche ,)."));
	connect(settings, &QPushButton::clicked, this, &RegieWindow::openSettings);
	bottom->addWidget(themeBtn, 0, Qt::AlignHCenter);
	bottom->addWidget(settings, 0, Qt::AlignHCenter);
	outer->addLayout(bottom);
	return rail;
}

QPushButton *RegieWindow::railButton(const QString &glyph, const QString &text, const QString &tip)
{
	auto *b = new RailButton(glyph + "\n" + text);
	b->setToolTip(tip);
	m_railTools->addWidget(b, 0, Qt::AlignHCenter);
	return b;
}

void RegieWindow::chooseGrid(QWidget *anchor)
{
	QMenu menu(this);
	const QStringList names{T("Toutes de la même taille"), T("Rangées de 3"), T("Une grande, les autres dessous")};
	for (int i = 0; i < names.size(); ++i) {
		QAction *a = menu.addAction(names[i]);
		a->setCheckable(true);
		a->setChecked(m_bar->gridStyle() == i);
		a->setData(i);
	}
	if (QAction *a = menu.exec(anchor->mapToGlobal(QPoint(anchor->width() + 4, 0)))) {
		m_bar->setGridStyle(a->data().toInt());
		appsettings::set("regie/grille", a->data().toInt());
	}
}

void RegieWindow::setView(int view)
{
	m_view = std::clamp(view, 0, 2);
	appsettings::set("regie/vue", m_view);
	for (int i = 0; i < m_viewButtons.size(); ++i)
		m_viewButtons[i]->setChecked(i == m_view);
	if (m_view != 2 && m_previewCanvas)
		setPlacing(false);
	while (QLayoutItem *it = m_center->takeAt(0))
		delete it;
	for (int c = 0; c < 6; ++c)
		m_center->setColumnStretch(c, 0);
	for (int r = 0; r < 3; ++r)
		m_center->setRowStretch(r, 0);
	const auto unfix = [](QWidget *w) {
		w->setMinimumSize(0, 0);
		w->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
	};
	unfix(m_bar);
	unfix(m_previewW);
	const bool drawer = m_drawerBox->property("open").toBool();
	m_drawerBox->setVisible(drawer);
	// The transition settings sit in the middle column in RÉAL., in the bottom bar otherwise.
	for (QWidget *w : m_ctrlTrans)
		w->setVisible(m_view != 2);
	m_transCol->setVisible(m_view == 2);
	// Right column: the 9:16 phone (GRILLE and RÉAL.) above the sources of the scene.
	m_side->setFixedWidth(300);
	m_side->show();
	m_phone->setVisible(m_view != 0 && appsettings::get("regie/telephone", true).toBool());
	if (m_phoneBtn) {
		const QSignalBlocker b(m_phoneBtn);
		m_phoneBtn->setChecked(m_phone->isVisible());
	}
	if (m_view == 1) { // grille: every camera, same 16:9 shape
		m_programW->hide();
		m_previewW->hide();
		m_bar->setLayoutMode(ShotBar::Grid);
		m_center->addWidget(m_bar, 0, 0);
		m_center->addWidget(m_side, 0, 1);
		m_center->addWidget(m_drawerBox, 0, 2);
		m_center->setColumnStretch(0, 1);
		m_bar->show();
		return;
	}
	m_programW->show();
	if (m_view == 0) { // une caméra: the programme and a row of shots under it
		m_previewW->hide();
		m_center->addWidget(m_programW, 0, 0);
		m_bar->setLayoutMode(ShotBar::Row);
		m_center->addWidget(m_bar, 1, 0);
		m_bar->setFixedHeight(150);
		m_center->addWidget(m_side, 0, 1, 2, 1);
		m_center->addWidget(m_drawerBox, 0, 2, 2, 1);
		m_center->setColumnStretch(0, 1);
		m_center->setRowStretch(0, 1);
		m_bar->show();
		return;
	}
	// réalisateur, like the studio mode of OBS: preview | transitions | programme,
	// the scenes in a row below, the sources of the scene and the phone at the right.
	m_previewW->show();
	m_center->addWidget(m_previewW, 0, 0);
	m_center->addWidget(m_transCol, 0, 1);
	m_center->addWidget(m_programW, 0, 2);
	m_bar->setLayoutMode(ShotBar::Row);
	m_bar->setFixedHeight(150);
	m_center->addWidget(m_bar, 1, 0, 1, 3);
	m_center->addWidget(m_side, 0, 3, 2, 1);
	m_center->addWidget(m_drawerBox, 0, 4, 2, 1);
	m_center->setColumnStretch(0, 1);
	m_center->setColumnStretch(2, 1);
	m_center->setRowStretch(0, 1);
	m_bar->show();
}

QWidget *RegieWindow::buildTransitionColumn()
{
	auto *f = panel();
	f->setFixedWidth(168);
	f->setStyleSheet(R"(
QPushButton#transPick { background: rgba(255,255,255,0.06); border: 1px solid rgba(255,255,255,0.10); border-radius: 8px;
  color: white; font-size: 11px; font-weight: 700; padding: 4px 2px; }
QPushButton#transPick:hover { background: rgba(255,255,255,0.13); }
QPushButton#transPick:checked { background: #1A5BFF; border-color: #1A5BFF; }
QSlider#tbarH::groove:horizontal { height: 8px; border-radius: 4px; background: rgba(255,255,255,0.10); }
QSlider#tbarH::sub-page:horizontal { border-radius: 4px; background: #FF3D57; }
QSlider#tbarH::add-page:horizontal { border-radius: 4px; background: rgba(255,255,255,0.10); }
QSlider#tbarH::handle:horizontal { width: 14px; margin: -6px 0; border-radius: 5px; background: white; border: 2px solid #1A5BFF; }
)");
	// In a scroll area: on a small screen (laptop) the column never makes the window taller than the screen.
	auto *outerV = new QVBoxLayout(f);
	outerV->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setStyleSheet("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }");
	auto *inner = new QWidget;
	scroll->setWidget(inner);
	outerV->addWidget(scroll);
	auto *v = new QVBoxLayout(inner);
	v->setContentsMargins(10, 10, 10, 10);
	v->setSpacing(5);
	v->addWidget(label(T("TRANSITION"), "eyebrow"));
	auto *grid = new QGridLayout;
	grid->setSpacing(4);
	const QList<QPair<QString, QString>> quick{
		{"cut_transition", T("Coupe")},       {"fade_transition", T("Fondu")},
		{"fade_to_color_transition:000000", T("Noir")}, {"studiospace_ruban", T("Ruban")},
		{"studiospace_zoom", T("Zoom")},       {"slide_transition:left", T("Glissé")},
		{"swipe_transition:left", T("Balayage")}, {"luma_wipe_transition:linear-h.png", T("Volet")},
		{Studio::kStinger, T("Vidéo logo")}};
	m_quickTrans.clear();
	for (int i = 0; i < quick.size(); ++i) {
		auto *b = new QPushButton(quick[i].second);
		b->setObjectName("transPick");
		b->setCheckable(true);
		b->setCursor(Qt::PointingHandCursor);
		b->setToolTip(Studio::transitionLabel(quick[i].first));
		const QString key = quick[i].first;
		connect(b, &QPushButton::clicked, this, [this, key] {
			chooseTransitionKind(key);
			refreshTransitionColumn();
		});
		grid->addWidget(b, i / 2, i % 2);
		m_quickTrans.push_back({key, b});
	}
	auto *all = new QPushButton(T("Toutes…"));
	all->setObjectName("transPick");
	all->setCheckable(true);
	all->setCursor(Qt::PointingHandCursor);
	all->setToolTip(QString(T("Les %1 transitions avec leur aperçu")).arg(Studio::allTransitions().size()));
	connect(all, &QPushButton::clicked, this, [this] {
		openTransitions(-1);
		refreshTransitionColumn();
	});
	grid->addWidget(all, quick.size() / 2, quick.size() % 2);
	m_quickTrans.push_back({QString(), all});
	v->addLayout(grid);

	auto *durHead = new QHBoxLayout;
	durHead->addWidget(label(T("DURÉE"), "micro"));
	durHead->addStretch();
	m_durLabel2 = label("", "value");
	durHead->addWidget(m_durLabel2);
	v->addSpacing(2);
	v->addLayout(durHead);
	m_durSlider2 = new QSlider(Qt::Horizontal);
	m_durSlider2->setRange(2, 30); // tenths of a second
	connect(m_durSlider2, &QSlider::valueChanged, this, [this](int d) {
		m_studio->setDurationMs(d * 100); // the bottom bar follows through transitionChanged
	});
	v->addWidget(m_durSlider2);

	// The T-bar, like on a vision mixer, lying flat: slide it to the right to
	// take the preview on air at your pace.
	v->addSpacing(2);
	auto *tHead = new QHBoxLayout;
	tHead->addWidget(label(T("À LA MAIN"), "micro"));
	tHead->addStretch();
	v->addLayout(tHead);
	m_tbar2 = new QSlider(Qt::Horizontal);
	m_tbar2->setObjectName("tbarH");
	m_tbar2->setRange(0, 1000);
	m_tbar2->setFixedHeight(22);
	m_tbar2->setCursor(Qt::SizeHorCursor);
	m_tbar2->setToolTip(T("Glissez vers la droite pour faire passer l'aperçu à l'antenne à votre rythme."));
	connect(m_tbar2, &QSlider::valueChanged, this, [this](int val) {
		if (m_tbar) {
			const QSignalBlocker b(m_tbar);
			m_tbar->setValue(val);
		}
		m_studio->setTBar(val / 1000.0);
	});
	v->addWidget(m_tbar2);

	// Couper, Auto and the 9:16 screen side by side, small.
	v->addSpacing(4);
	auto *cut = new QPushButton(T("COUPER"));
	cut->setObjectName("cutButton");
	cut->setCursor(Qt::PointingHandCursor);
	cut->setToolTip(T("L'aperçu passe à l'antenne tout de suite. Raccourci : Espace"));
	auto *autoB = new QPushButton(T("AUTO"));
	autoB->setObjectName("autoButton");
	autoB->setCursor(Qt::PointingHandCursor);
	autoB->setToolTip(T("L'aperçu passe à l'antenne avec la transition choisie. Raccourci : Entrée"));
	for (QPushButton *b : {cut, autoB}) {
		b->setStyleSheet("padding: 3px 2px; font-size: 10px; min-height: 0px; border-radius: 7px;");
		b->setFixedHeight(26);
		b->setMinimumWidth(0);
	}
	connect(cut, &QPushButton::clicked, m_studio, &Studio::cut);
	connect(autoB, &QPushButton::clicked, m_studio, &Studio::autoTransition);
	m_phoneBtn = new QPushButton(T("9:16"));
	m_phoneBtn->setObjectName("transPick");
	m_phoneBtn->setCheckable(true);
	m_phoneBtn->setCursor(Qt::PointingHandCursor);
	m_phoneBtn->setFixedHeight(26);
	m_phoneBtn->setMinimumWidth(0);
	m_phoneBtn->setToolTip(T("Écran 9:16 : afficher ou masquer l'écran vertical du téléphone"));
	connect(m_phoneBtn, &QPushButton::toggled, this, &RegieWindow::setPhoneShown);
	auto *btnRow = new QHBoxLayout;
	btnRow->setSpacing(4);
	btnRow->addWidget(cut, 4);
	btnRow->addWidget(autoB, 3);
	btnRow->addWidget(m_phoneBtn, 3);
	v->addLayout(btnRow);
	v->addStretch(1);
	// Space, Entrée, 1-9 stay the régie's keys after a click in the column.
	for (QWidget *w : f->findChildren<QWidget *>())
		if (qobject_cast<QPushButton *>(w) || qobject_cast<QSlider *>(w))
			w->setFocusPolicy(Qt::NoFocus);
	refreshTransitionColumn();
	return f;
}

void RegieWindow::refreshTransitionColumn()
{
	if (!m_durSlider2)
		return;
	const QString id = m_studio->transitionId();
	bool known = false;
	for (const auto &q : m_quickTrans)
		if (!q.first.isEmpty() && q.first == id)
			known = true;
	for (const auto &q : m_quickTrans) {
		const QSignalBlocker b(q.second);
		q.second->setChecked(q.first.isEmpty() ? !known : q.first == id);
		if (q.first.isEmpty()) {
			// Another transition chosen in « Toutes »: its name on the button.
			QString t = known ? T("Toutes…") : Studio::transitionLabel(id);
			if (t.size() > 11)
				t = t.left(10) + "…";
			q.second->setText(t);
			q.second->setToolTip(known ? QString(T("Les %1 transitions avec leur aperçu")).arg(Studio::allTransitions().size())
						   : Studio::transitionLabel(id));
		}
	}
	const QSignalBlocker b(m_durSlider2);
	m_durSlider2->setValue(m_studio->durationMs() / 100);
	m_durLabel2->setText(QString("%1 s").arg(m_studio->durationMs() / 1000.0, 0, 'f', 1));
}

void RegieWindow::chooseTransitionKind(const QString &id)
{
	if (id != Studio::kStinger) {
		m_studio->setTransition(id);
		return;
	}
	if (!m_studio->stingerFile().isEmpty()) {
		m_studio->setTransition(Studio::kStinger);
		return;
	}
	const QString f = QFileDialog::getOpenFileName(this, T("Vidéo de transition"), {},
						       T("Vidéos avec transparence (*.webm *.mov *.mp4 *.mkv)"));
	if (f.isEmpty())
		return;
	bool ok = false;
	const int ms = QInputDialog::getInt(this, T("Vidéo de transition"),
					    T("À quel moment de la vidéo le plan change (millisecondes) ?"),
					    m_studio->stingerPointMs(), 0, 10000, 50, &ok);
	m_studio->setStinger(f, ok ? ms : m_studio->stingerPointMs());
}

void RegieWindow::setPhoneShown(bool on)
{
	appsettings::set("regie/telephone", on);
	m_phone->setVisible(on && m_view != 0);
	if (m_phoneBtn) {
		const QSignalBlocker b(m_phoneBtn);
		m_phoneBtn->setChecked(m_phone->isVisible());
	}
}

void RegieWindow::setPlacing(bool on)
{
	const int shot = m_studio->preview();
	if (on && (m_view != 2 || shot < 0)) {
		// No preview picture on screen in this view: the scene composer does the same, in its own window.
		on = false;
		if (shot >= 0)
			openSceneEditor(shot);
	}
	if (on) {
		m_studio->makeFree(shot); // its elements are placed by hand from now on
		if (!m_previewCanvas) {
			m_previewCanvas = new SceneCanvas(m_studio);
			m_previewStack->addWidget(m_previewCanvas);
			connect(m_previewCanvas, &SceneCanvas::selectionChanged, m_sourcesPanel, &SourcesPanel::selectItem);
			connect(m_previewCanvas, &SceneCanvas::edited, m_sourcesPanel, &SourcesPanel::refreshSoon);
			connect(m_previewCanvas, &SceneCanvas::deleteWanted, this, [this] {
				obs_sceneitem_t *it = m_previewCanvas->selected();
				if (!it)
					return;
				m_previewCanvas->beginEdit();
				m_previewCanvas->select(nullptr);
				obs_sceneitem_remove(it);
				m_previewCanvas->endEdit();
			});
			connect(m_previewCanvas, &SceneCanvas::contextMenuWanted, this, [this](obs_sceneitem_t *it, QPoint) {
				m_sourcesPanel->selectItem(it);
			});
			connect(m_previewCanvas, &SceneCanvas::dropped, this, [this](const QString &name, QPointF at) {
				obs_source_t *src = obs_get_source_by_name(name.toUtf8().constData());
				if (!src)
					return;
				m_previewCanvas->beginEdit();
				if (obs_sceneitem_t *it = m_studio->addToScene(m_studio->preview(), src)) {
					vec2 pos = {float(at.x()), float(at.y())};
					obs_sceneitem_set_pos(it, &pos);
					m_previewCanvas->select(it);
				}
				m_previewCanvas->endEdit();
				obs_source_release(src);
			});
		}
		m_previewCanvas->setShot(shot);
		m_previewCanvas->select(m_sourcesPanel->current());
		m_previewStack->setCurrentWidget(m_previewCanvas);
		m_previewCanvas->setFocus();
	} else if (m_previewCanvas) {
		// The canvas reads the picture back from libobs: gone when not used, so nothing is spent on it.
		m_previewStack->setCurrentIndex(0);
		m_previewStack->removeWidget(m_previewCanvas);
		m_previewCanvas->deleteLater();
		m_previewCanvas = nullptr;
	}
	m_sourcesPanel->setPlacing(on);
	const QSignalBlocker b(m_placeBtn);
	m_placeBtn->setChecked(on);
}

void RegieWindow::addNewSourceTo(int shot)
{
	AddSourceDialog dlg(m_studio, this);
	if (dlg.exec() != QDialog::Accepted || !dlg.added() || !m_studio->library().contains(dlg.added()))
		return;
	if (shot >= 0 && shot < m_studio->shots().size())
		m_sourcesPanel->addSource(dlg.added());
}

void RegieWindow::showDrawer(int page)
{
	m_drawerBox->setProperty("open", page >= 0);
	if (page >= 0)
		m_drawer->setCurrentIndex(page);
	m_drawerBox->setVisible(page >= 0);
	m_habBtn->setChecked(page == 0);
	m_dirBtn->setChecked(page == 1);
}

void RegieWindow::toggleTheme()
{
	theme::setVariant(theme::variant() == "noir" ? "bleu" : "noir");
	setStyleSheet(theme::styleSheet());
	update();
}

QWidget *RegieWindow::buildDirectorPanel()
{
	auto *w = new QWidget;
	auto *pv = new QVBoxLayout(w);
	pv->setContentsMargins(0, 0, 0, 0);
	pv->setSpacing(12);
	pv->addWidget(label(T("RÉALISATEUR AUTO"), "eyebrow"));
	m_directorInfo = label(T("Celui qui parle passe à l'antenne, un plan large quand plusieurs parlent."), "muted");
	m_directorInfo->setWordWrap(true);
	pv->addWidget(m_directorInfo);
	auto *rules = new QPushButton(T("Règles du réalisateur  (U)"));
	rules->setObjectName("wide");
	rules->setCursor(Qt::PointingHandCursor);
	connect(rules, &QPushButton::clicked, this, [this] {
		DirectorRulesDialog dlg(m_director, m_mixer, m_studio, this);
		dlg.exec();
	});
	auto *subs = new QPushButton(T("Sous-titres en direct  (S)"));
	subs->setObjectName("wide");
	subs->setCursor(Qt::PointingHandCursor);
	connect(subs, &QPushButton::clicked, this, &RegieWindow::openSubtitles);
	auto *faces = new QPushButton(T("Repérer les visages"));
	faces->setObjectName("wide");
	faces->setCursor(Qt::PointingHandCursor);
	faces->setToolTip(T("Une seule caméra large : cliquez sur chaque visage, il devient un plan serré appelé par son micro."));
	connect(faces, &QPushButton::clicked, this, [this] {
		FaceMarkDialog dlg(m_studio, m_director, m_mixer, m_engine, this);
		dlg.exec();
	});
	if (!m_faceTrack)
		m_faceTrack = new FaceTracker(m_studio, m_director, m_engine, this);
	auto *follow = new QPushButton;
	follow->setObjectName("wide");
	follow->setCheckable(true);
	follow->setCursor(Qt::PointingHandCursor);
	follow->setToolTip(T("Les plans serrés des visages suivent la personne quand elle bouge, en douceur."));
	auto showFollow = [follow](bool on) {
		follow->setChecked(on);
		follow->setText(on ? T("● Suivre les visages : oui") : T("Suivre les visages : non"));
	};
	showFollow(m_faceTrack->enabled());
	connect(follow, &QPushButton::toggled, m_faceTrack, &FaceTracker::setEnabled);
	connect(m_faceTrack, &FaceTracker::enabledChanged, follow, showFollow);
	auto *person = new QPushButton(T("Suivre une personne…"));
	person->setObjectName("wide");
	person->setCursor(Qt::PointingHandCursor);
	person->setToolTip(T("Un plan découpé dans une caméra fixe suit la personne choisie (prédicateur, chanteur) sur la scène."));
	connect(person, &QPushButton::clicked, this, &RegieWindow::openSubjects);
	pv->addWidget(rules);
	pv->addWidget(faces);
	pv->addWidget(follow);
	pv->addWidget(person);
	auto *keys = new QPushButton(T("Raccourcis globaux…"));
	keys->setObjectName("wide");
	keys->setCursor(Qt::PointingHandCursor);
	keys->setToolTip(T("Piloter la régie au clavier même quand une autre fenêtre est devant."));
	connect(keys, &QPushButton::clicked, this, [this] {
		HotkeysDialog dlg(this);
		dlg.exec();
	});
	pv->addWidget(keys);
	pv->addWidget(subs);
	pv->addStretch();
	return w;
}

QWidget *RegieWindow::buildHabillagePanel()
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(12);
	auto *gh = new QHBoxLayout;
	gh->addWidget(label(T("HABILLAGE"), "eyebrow"));
	gh->addStretch();
	auto *studioBtn = new QPushButton(T("Studio · H"));
	studioBtn->setObjectName("pill");
	studioBtn->setCursor(Qt::PointingHandCursor);
	studioBtn->setToolTip(T("Ouvre le studio d'habillage (raccourci : H)."));
	connect(studioBtn, &QPushButton::clicked, this, &RegieWindow::openHabillage);
	gh->addWidget(studioBtn);
	v->addLayout(gh);
	m_gfxGrid = new QGridLayout;
	m_gfxGrid->setSpacing(8);
	v->addLayout(m_gfxGrid);
	connect(m_habillage, &Habillage::onAirChanged, this, &RegieWindow::rebuildGraphics);
	connect(m_habillage, &Habillage::changed, this, &RegieWindow::rebuildGraphics);
	rebuildGraphics();
	v->addStretch();
	return w;
}

QWidget *RegieWindow::buildControlBar()
{
	auto *bar = capsule();
	auto *h = new QHBoxLayout(bar);
	h->setContentsMargins(16, 8, 10, 8);
	h->setSpacing(16);

	// Transition kind: a menu, its name in the cell.
	m_transBtn = new QPushButton;
	m_transBtn->setObjectName("cellBtn");
	m_transBtn->setCursor(Qt::PointingHandCursor);
	const auto refreshKind = [this] {
		QString label = Studio::transitionLabel(m_studio->transitionId());
		if (label.size() > 16)
			label = label.left(15) + "…";
		m_transBtn->setText(label + "  ▾");
	};
	refreshKind();
	connect(m_studio, &Studio::transitionChanged, m_transBtn, refreshKind);
	connect(m_transBtn, &QPushButton::clicked, this, [this] {
		QMenu menu(this);
		QAction *all = menu.addAction(QString(T("Toutes les transitions (%1) avec aperçu…")).arg(Studio::allTransitions().size()));
		QFont bold = all->font();
		bold.setBold(true);
		all->setFont(bold);
		connect(all, &QAction::triggered, this, [this] { openTransitions(-1); });
		menu.addSeparator();
		for (const auto &k : Studio::transitionKinds()) {
			QAction *a = menu.addAction(k.label);
			a->setCheckable(true);
			a->setChecked(k.id == m_studio->transitionId());
			const QString id = k.id;
			connect(a, &QAction::triggered, this, [this, id] { chooseTransitionKind(id); });
		}
		if (!m_studio->stingerFile().isEmpty()) {
			menu.addSeparator();
			menu.addAction(T("Changer la vidéo de transition…"), this, [this] {
				const QString f = QFileDialog::getOpenFileName(this, T("Vidéo de transition"), {},
									       T("Vidéos avec transparence (*.webm *.mov *.mp4 *.mkv)"));
				if (!f.isEmpty())
					m_studio->setStinger(f, m_studio->stingerPointMs());
			});
		}
		menu.exec(m_transBtn->mapToGlobal(QPoint(0, -int(menu.sizeHint().height()) - 6)));
	});
	m_ctrlTrans << cell(T("TRANSITION"), m_transBtn);
	h->addWidget(m_ctrlTrans.last());

	auto *durRow = new QWidget;
	auto *dr = new QHBoxLayout(durRow);
	dr->setContentsMargins(0, 0, 0, 0);
	dr->setSpacing(8);
	m_durSlider = new QSlider(Qt::Horizontal);
	m_durSlider->setRange(2, 30); // tenths of a second
	m_durSlider->setValue(m_studio->durationMs() / 100);
	m_durSlider->setFixedWidth(90);
	m_durLabel = label(QString("%1 s").arg(m_studio->durationMs() / 1000.0, 0, 'f', 1), "value");
	connect(m_durSlider, &QSlider::valueChanged, this, [this](int d) {
		m_studio->setDurationMs(d * 100);
		m_durLabel->setText(QString("%1 s").arg(d / 10.0, 0, 'f', 1));
	});
	dr->addWidget(m_durSlider);
	dr->addWidget(m_durLabel);
	m_ctrlTrans << cell(T("DURÉE"), durRow);
	h->addWidget(m_ctrlTrans.last());

	m_tbar = new QSlider(Qt::Horizontal);
	m_tbar->setRange(0, 1000);
	m_tbar->setFixedWidth(150);
	m_tbar->setToolTip(T("Glissez pour faire la transition à la main."));
	connect(m_tbar, &QSlider::valueChanged, this, [this](int val) {
		if (m_tbar2) {
			const QSignalBlocker b(m_tbar2);
			m_tbar2->setValue(val);
		}
		m_studio->setTBar(val / 1000.0);
	});
	m_ctrlTrans << cell(T("À LA MAIN"), m_tbar);
	h->addWidget(m_ctrlTrans.last());
	m_ctrlTrans << separator();
	h->addWidget(m_ctrlTrans.last());

	m_directorToggle = new QCheckBox;
	m_directorToggle->setToolTip(T("Celui qui parle passe à l'antenne. Une touche de plan reprend la main."));
	connect(m_directorToggle, &QCheckBox::toggled, this, [this](bool on) {
		if (on && m_director->rules().voiceShot.isEmpty()) {
			m_directorToggle->setChecked(false);
			DirectorRulesDialog dlg(m_director, m_mixer, m_studio, this);
			dlg.exec();
			return;
		}
		m_director->setEnabled(on);
	});
	h->addWidget(cell(T("RÉAL. AUTO"), m_directorToggle));
	// How long a shot stays on air at least before the director may change it.
	auto *hold = new QPushButton;
	hold->setObjectName("modeChip");
	hold->setCursor(Qt::PointingHandCursor);
	hold->setToolTip(T("Temps minimum d'un plan avant que le réalisateur auto change de caméra."));
	auto showHold = [this, hold] {
		const int ms = m_director->rules().minShotMs;
		hold->setText((ms < 4000 ? QString(T("Rapide")) : QString(T("%1 s")).arg(ms / 1000)) + "  ▾");
	};
	showHold();
	connect(hold, &QPushButton::clicked, this, [this, hold, showHold] {
		QMenu menu(this);
		const QList<QPair<QString, int>> list{{T("Rapide (2 s)"), 2000}, {T("6 s"), 6000}, {T("10 s"), 10000}};
		for (const auto &[text, ms] : list) {
			QAction *a = menu.addAction(text);
			a->setCheckable(true);
			a->setChecked(ms == 2000 ? m_director->rules().minShotMs < 4000 : std::abs(m_director->rules().minShotMs - ms) < 500);
			a->setData(ms);
		}
		if (QAction *a = menu.exec(hold->mapToGlobal(QPoint(0, -menu.sizeHint().height())))) {
			m_director->rules().minShotMs = a->data().toInt();
			m_director->rulesChanged();
			showHold();
		}
	});
	connect(m_director, &AutoDirector::stateChanged, hold, showHold);
	h->addWidget(cell(T("MAINTIEN"), hold));
	h->addWidget(separator());

	auto *hi = new QPushButton(T("★  Moment fort"));
	hi->setObjectName("marker");
	hi->setCursor(Qt::PointingHandCursor);
	hi->setToolTip(T("Raccourci : M. Pendant le direct ou l'enregistrement, les dernières secondes deviennent un "
			 "extrait prêt à poster."));
	auto *cutm = new QPushButton(T("✂  À couper"));
	cutm->setObjectName("markerAlt");
	cutm->setCursor(Qt::PointingHandCursor);
	cutm->setToolTip(T("Raccourci : X. Marque un passage à retirer au montage."));
	connect(hi, &QPushButton::clicked, this, [this] { highlight(); });
	connect(cutm, &QPushButton::clicked, this, [this] { m_studio->addMarker(Marker::Cut); });
	auto *chap = new QPushButton(T("▣  Chapitre"));
	chap->setObjectName("markerAlt");
	chap->setCursor(Qt::PointingHandCursor);
	chap->setToolTip(T("Raccourci : N. Début d'un chapitre (chapitres YouTube, montage)."));
	connect(chap, &QPushButton::clicked, this, [this] { m_studio->addMarker(Marker::Chapter); });
	auto *list = new QPushButton(T("Repères"));
	list->setObjectName("markerAlt");
	list->setCursor(Qt::PointingHandCursor);
	list->setToolTip(T("Tous les repères du direct, à nommer (touche G)."));
	connect(list, &QPushButton::clicked, this, &RegieWindow::openReperes);
	m_momentsButton = new QPushButton(T("Extraits"));
	m_momentsButton->setObjectName("markerAlt");
	m_momentsButton->setCursor(Qt::PointingHandCursor);
	m_momentsButton->setToolTip(T("Les extraits prêts à poster (touche Q)."));
	connect(m_momentsButton, &QPushButton::clicked, this, &RegieWindow::openMoments);
	// Slow-motion replay on air, with its settings in the arrow menu.
	auto *replay = new QPushButton(T("⟲  Ralenti"));
	replay->setObjectName("marker");
	replay->setCursor(Qt::PointingHandCursor);
	replay->setToolTip(T("Raccourci : B. Les dernières secondes repassent au ralenti à l'antenne, puis retour au plan. "
			     "Pendant l'enregistrement."));
	connect(replay, &QPushButton::clicked, this, &RegieWindow::playReplay);
	auto *replayMenu = new QPushButton(QStringLiteral("▾"));
	replayMenu->setObjectName("markerAlt");
	replayMenu->setCursor(Qt::PointingHandCursor);
	replayMenu->setToolTip(T("Réglages du ralenti : caméra, durée, vitesse."));
	connect(replayMenu, &QPushButton::clicked, this, [this, replayMenu] {
		QMenu menu(this);
		menu.addSection(T("Caméra"));
		auto addAngle = [&](int a, const QString &name) {
			QAction *act = menu.addAction(name);
			act->setCheckable(true);
			act->setChecked(m_replay->angle() == a);
			connect(act, &QAction::triggered, this, [this, a] { m_replay->setAngle(a); });
		};
		addAngle(-1, T("Programme"));
		for (int i = 0; i < m_iso->angleCount(); ++i)
			addAngle(i, QString("%1 · %2").arg(i + 1).arg(m_iso->angleName(i)));
		if (m_iso->angleCount() == 0) {
			QAction *none = menu.addAction(T("Les caméras apparaissent pendant l'enregistrement"));
			none->setEnabled(false);
		}
		menu.addSection(T("Durée rejouée"));
		for (int sec : {5, 8, 10, 15}) {
			QAction *act = menu.addAction(QString(T("%1 secondes")).arg(sec));
			act->setCheckable(true);
			act->setChecked(m_replay->seconds() == sec);
			connect(act, &QAction::triggered, this, [this, sec] { m_replay->setSeconds(sec); });
		}
		menu.addSection(T("Vitesse"));
		for (int sp : {25, 50, 75}) {
			QAction *act = menu.addAction(QString("%1 %").arg(sp));
			act->setCheckable(true);
			act->setChecked(m_replay->speedPercent() == sp);
			connect(act, &QAction::triggered, this, [this, sp] { m_replay->setSpeedPercent(sp); });
		}
		menu.exec(replayMenu->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
	});
	// The replay engine is made after this bar: its label follows it from there.
	m_replayButton = replay;
	auto *replayBox = new QWidget;
	auto *rb = new QHBoxLayout(replayBox);
	rb->setContentsMargins(0, 0, 0, 0);
	rb->setSpacing(4);
	rb->addWidget(replay);
	rb->addWidget(replayMenu);
	h->addWidget(cell(T("MOMENT"), hi));
	h->addWidget(cell(T("RALENTI"), replayBox));
	h->addWidget(cell(T("MONTAGE"), cutm));
	h->addWidget(cell(T("YOUTUBE"), chap));
	h->addWidget(cell(T("LISTE"), list));
	h->addWidget(cell(T("À POSTER"), m_momentsButton));
	h->addStretch(1);

	auto *cut = new QPushButton(T("COUPER"));
	cut->setObjectName("cutButton");
	cut->setCursor(Qt::PointingHandCursor);
	cut->setToolTip(T("Raccourci : Espace"));
	auto *autoB = new QPushButton(T("AUTO"));
	autoB->setObjectName("autoButton");
	autoB->setCursor(Qt::PointingHandCursor);
	autoB->setToolTip(T("Raccourci : Entrée"));
	connect(cut, &QPushButton::clicked, m_studio, &Studio::cut);
	connect(autoB, &QPushButton::clicked, m_studio, &Studio::autoTransition);
	h->addWidget(cut);
	h->addWidget(autoB);
	m_ctrlTrans << cut << autoB;
	return bar;
}

QWidget *RegieWindow::buildAudioPanel()
{
	auto *p = capsule();
	auto *h = new QHBoxLayout(p);
	h->setContentsMargins(16, 8, 10, 8);
	h->setSpacing(14);
	auto *title = label(T("● AUDIO"), "micro");
	title->setStyleSheet("color:#22C55E;");
	h->addWidget(title);
	m_meters = new QHBoxLayout;
	m_meters->setSpacing(14);
	h->addLayout(m_meters, 1);
	rebuildAudio();
	connect(m_mixer, &AudioMixer::changed, this, &RegieWindow::rebuildAudio);
	auto *open = new QPushButton(T("🎧  CONSOLE  ·  C"));
	open->setText(T("CONSOLE  ·  C"));
	open->setObjectName("pill");
	open->setCursor(Qt::PointingHandCursor);
	connect(open, &QPushButton::clicked, this, &RegieWindow::openAudioConsole);
	h->addWidget(open);

	// Master level, refreshed from the mix.
	auto *timer = new QTimer(p);
	connect(timer, &QTimer::timeout, this, [this] {
		if (m_masterMeter)
			m_masterMeter->setLevelDb(m_mixer->masterPeakDb());
	});
	timer->start(50);
	return p;
}

void RegieWindow::rebuildAudio()
{
	if (!m_meters)
		return;
	while (QLayoutItem *it = m_meters->takeAt(0)) {
		if (it->widget())
			delete it->widget();
		delete it;
	}
	m_masterMeter = nullptr;
	// One strip per microphone: number and name over a horizontal meter.
	auto strip = [this](VuMeter *m, const QString &text, bool master) {
		auto *col = new QWidget;
		auto *cl = new QVBoxLayout(col);
		cl->setContentsMargins(0, 0, 0, 0);
		cl->setSpacing(3);
		auto *name = label(text, "micro");
		if (master)
			name->setStyleSheet("color:#FFFFFF;");
		name->setTextFormat(Qt::RichText);
		// Too low / too loud: said beside the name, with what to do.
		connect(m, &VuMeter::alertChanged, name, [name, text](int st) {
			if (st == LevelWatch::High) {
				name->setText(text.toHtmlEscaped() + QStringLiteral("  <span style='color:#FF3D57'>● ") + T("TROP FORT") + "</span>");
				name->setToolTip(T("Le son sature : baissez le gain du micro sur la carte son ou la console."));
			} else if (st == LevelWatch::Low) {
				name->setText(text.toHtmlEscaped() + QStringLiteral("  <span style='color:#FFC83D'>● ") + T("TROP BAS") + "</span>");
				name->setToolTip(T("On entend la personne, mais trop faiblement : montez le gain ou rapprochez le micro."));
			} else {
				name->setText(text.toHtmlEscaped());
				name->setToolTip(QString());
			}
		});
		cl->addWidget(name);
		m->setFixedHeight(12);
		m->setMinimumWidth(master ? 120 : 80);
		cl->addWidget(m);
		m_meters->addWidget(col, 1);
	};
	const auto strips = m_mixer->strips();
	int shown = 0;
	for (const AudioMixer::Strip &s : strips) {
		if (shown >= 8)
			break;
		auto *m = new VuMeter;
		m->attach(s.source);
		QString n = s.name.toUpper();
		if (n.size() > 14)
			n = n.left(13) + "…";
		strip(m, QString("%1  %2").arg(++shown).arg(n), false);
	}
	if (!shown)
		m_meters->addWidget(label(T("Aucun son pour l'instant"), "muted"), 1);
	if (strips.size() > shown)
		m_meters->addWidget(label(QString(T("+%1 autres")).arg(strips.size() - shown), "muted"));
	m_masterMeter = new VuMeter;
	strip(m_masterMeter, T("SORTIE"), true);
}

void RegieWindow::openAddSource()
{
	AddSourceDialog dlg(m_studio, this);
	dlg.exec();
}

void RegieWindow::addMenu(QWidget *anchor)
{
	QMenu menu(this);
	menu.addAction(T("Nouvelle scène vide (à composer à la souris)"), this, [this] {
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Nouvelle scène"), T("Nom de la scène"), QLineEdit::Normal,
							   QString(T("Scène %1")).arg(m_studio->shots().size() + 1), &ok);
		if (ok && !name.trimmed().isEmpty())
			openSceneEditor(m_studio->addScene(name.trimmed()));
	});
	menu.addAction(T("Ajouter une source (caméra, téléphone, invité, vidéo…)"), this, &RegieWindow::openAddSource);
	menu.addAction(T("Toutes les sources…"), this, &RegieWindow::openSources);
	menu.addSeparator();
	menu.addAction(T("Scène toute faite : duo, incrustation, trio…"), this, &RegieWindow::openCompose);
	menu.exec(anchor ? anchor->mapToGlobal(QPoint(0, anchor->height())) : QCursor::pos());
}

void RegieWindow::openSceneEditor(int shot)
{
	if (m_studio->shots().isEmpty())
		shot = m_studio->addScene(T("Scène 1"));
	if (!m_sceneEditor) {
		m_sceneEditor = new SceneEditor(m_studio, shot, this);
		connect(m_sceneEditor, &SceneEditor::transitionsWanted, this, &RegieWindow::openTransitions);
	} else
		m_sceneEditor->setShot(shot);
	m_sceneEditor->show();
	m_sceneEditor->raise();
	m_sceneEditor->activateWindow();
}

void RegieWindow::openTransitions(int shot)
{
	TransitionsDialog dlg(m_studio, shot, this);
	dlg.exec();
}

void RegieWindow::openSources()
{
	SourcesDialog dlg(m_studio, this);
	connect(&dlg, &SourcesDialog::editScene, this, [this, &dlg](int shot) {
		dlg.accept();
		openSceneEditor(shot);
	});
	dlg.exec();
}

void RegieWindow::openCompose()
{
	ComposeDialog dlg(m_studio, this);
	dlg.exec();
}

void RegieWindow::openViewEditor(int shot)
{
	if (shot < 0 || shot >= m_studio->shots().size())
		return;
	ViewEditor dlg(m_studio, shot, this);
	dlg.exec();
}

void RegieWindow::openAudioConsole()
{
	AudioConsole dlg(m_mixer, this);
	connect(&dlg, &AudioConsole::clapWanted, this, [this, &dlg] {
		ClapSyncDialog clap(m_studio, m_mixer, m_engine, &dlg);
		clap.exec();
		dlg.refresh();
	});
	dlg.exec();
	emit m_mixer->changed(); // faders and buttons moved: refresh and save
}

void RegieWindow::refreshTitles()
{
	const auto &shots = m_studio->shots();
	const int pg = m_studio->program(), pv = m_studio->preview();
	m_programName->setText(pg >= 0 ? shots[pg].name : QString());
	m_programSub->setText(pg >= 0 ? shots[pg].subtitle : QString());
	m_previewName->setText(pv >= 0 ? shots[pv].name : QString());
	m_previewSub->setText(pv >= 0 ? shots[pv].subtitle : QString());
	m_previewDisplay->setSource(m_studio->shotSource(pv));
}

void RegieWindow::refreshStatus()
{
	const EngineStats s = m_engine->stats();
	m_engineChip->setText(QString(T("%1 ms")).arg(s.frameTimeMs, 0, 'f', 1));
	{
		obs_video_info ovi = {};
		if (obs_get_video_info(&ovi) && m_programInfo)
			m_programInfo->setText(QString("%1p · %2 i/s · %3")
						       .arg(ovi.output_height)
						       .arg(ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 0, 0, 'g', 4)
						       .arg(m_studio->transitionId().isEmpty() ? QString() : m_transBtn->text().remove("  ▾")));
	}
	QStorageInfo disk(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
	if (!disk.isValid())
		disk = QStorageInfo(QDir::homePath());
	m_diskChip->setText(QString(T("%1 Go")).arg(disk.bytesAvailable() / 1e9, 0, 'f', 0));
	m_clockChip->setText(QTime::currentTime().toString("HH:mm"));

	auto chip = [](QPushButton *b, const QString &text, bool on) {
		b->setText(text);
		if (b->property("off").toBool() == on) {
			b->setProperty("off", !on);
			b->style()->unpolish(b);
			b->style()->polish(b);
		}
	};
	const auto hms = [](qint64 ms) { return QTime(0, 0).addMSecs(int(ms)).toString("HH:mm:ss"); };
	chip(m_recChip, T("●  REC  ") + hms(m_broadcaster->recordMs()), m_broadcaster->recording());
	chip(m_liveChip, T("●  LIVE  ") + hms(m_broadcaster->streamMs()), m_broadcaster->streaming());
}

void RegieWindow::rebuildGraphics()
{
	while (QLayoutItem *it = m_gfxGrid->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	const auto &list = m_habillage->graphics();
	// The mode decides which graphics come first.
	const QStringList quick = m_modes->current().quick;
	QVector<int> order;
	for (const QString &kind : quick)
		for (int i = 0; i < list.size(); ++i)
			if (Habillage::kindId(list[i].kind) == kind && !order.contains(i))
				order << i;
	for (int i = 0; i < list.size(); ++i)
		if (!order.contains(i))
			order << i;
	int row = 0;
	if (!quick.isEmpty() && quick.first() == "verset") { // Église: step through the verses
		auto *prev = new QPushButton(T("◀  Verset"));
		auto *next = new QPushButton(T("Verset  ▶"));
		for (QPushButton *b : {prev, next}) {
			b->setObjectName("gfxStep");
			b->setCursor(Qt::PointingHandCursor);
		}
		prev->setToolTip(T("Verset précédent à l'antenne (touche ←)"));
		next->setToolTip(T("Verset suivant à l'antenne (touche →)"));
		connect(prev, &QPushButton::clicked, this, [this] { m_habillage->stepVerse(-1); });
		connect(next, &QPushButton::clicked, this, [this] { m_habillage->stepVerse(1); });
		m_gfxGrid->addWidget(prev, 0, 0);
		m_gfxGrid->addWidget(next, 0, 1);
		row = 1;
	}
	const int shown = std::min<int>(int(order.size()), 16);
	for (int n = 0; n < shown; ++n) {
		const int i = order[n];
		const Graphic &g = list[i];
		QString text = g.kind == GraphicKind::Subtitle ? g.text : g.title;
		if (g.kind == GraphicKind::Logo || text.isEmpty())
			text = Habillage::kindLabel(g.kind);
		if (text.length() > 18)
			text = text.left(17) + "…";
		auto *b = new QPushButton(text);
		b->setObjectName("gfxPill");
		b->setCheckable(true);
		b->setChecked(g.onAir);
		b->setCursor(Qt::PointingHandCursor);
		b->setToolTip(Habillage::kindLabel(g.kind) + (g.onAir ? T(" · à l'antenne") : T(" · cliquez pour afficher")));
		connect(b, &QPushButton::clicked, this, [this, i] { m_habillage->toggle(i); });
		m_gfxGrid->addWidget(b, row + n / 2, n % 2);
	}
	if (list.isEmpty())
		m_gfxGrid->addWidget(label(T("Aucun graphique"), "muted"), row, 0);
}

void RegieWindow::refreshMode()
{
	m_modeButton->setText(T(m_modes->current().name) + "  ▾");
	m_modeButton->setToolTip(T(m_modes->current().description));
	rebuildGraphics();
}

void RegieWindow::applyScreens()
{
	const QString screens = m_modes->current().screens;
	if (screens == "un") {
		if (m_multiview)
			m_multiview->close();
		return;
	}
	if (!m_multiview)
		m_multiview = new MultiviewWindow(m_studio, this);
	QScreen *mine = screen();
	QScreen *other = nullptr;
	for (QScreen *sc : QGuiApplication::screens())
		if (sc != mine)
			other = sc;
	if (screens == "deux" && other)
		m_multiview->placeOn(other, true);
	else
		m_multiview->placeOn(mine, false);
}

void RegieWindow::openMultiviewForTest()
{
	if (!m_multiview)
		toggleMultiview();
}

void RegieWindow::toggleMultiview()
{
	if (m_multiview) {
		m_multiview->close();
		return;
	}
	m_multiview = new MultiviewWindow(m_studio, this);
	QScreen *other = nullptr;
	for (QScreen *sc : QGuiApplication::screens())
		if (sc != screen())
			other = sc;
	m_multiview->placeOn(other ? other : screen(), other != nullptr);
}

void RegieWindow::openModes()
{
	ModesDialog dlg(m_modes, this);
	dlg.exec();
}

void RegieWindow::openSettings()
{
	SettingsDialog dlg(m_engine, this);
	dlg.exec();
}

void RegieWindow::openHabillage()
{
	HabillageDialog dlg(m_habillage, m_engine, m_broadcaster, this);
	dlg.exec();
}

void RegieWindow::openVertical()
{
	VerticalDialog dlg(m_vertical, m_broadcaster, this);
	dlg.exec();
}

void RegieWindow::highlight(bool automatic)
{
	m_studio->addMarker(Marker::Highlight, automatic ? T("Applaudissements") : QString());
	const qint64 now = m_studio->sessionMs();
	m_lastMomentMs = now;
	if (m_broadcaster->momentsReady()) {
		const int before = m_broadcaster->momentSeconds(), after = m_broadcaster->momentAfter();
		m_moments->begin(m_engine->grabProgram(false).scaled(480, 270, Qt::KeepAspectRatio, Qt::SmoothTransformation),
				 m_broadcaster->momentsFolder(), before + after, automatic);
		m_moments->setSpan(0, now - before * 1000, now + after * 1000);
		if (after > 0) {
			// The memory keeps running: write the clip once the seconds after the ★ are in.
			QTimer::singleShot(after * 1000, this, [this] {
				if (m_broadcaster->momentsReady())
					m_broadcaster->saveMoment();
			});
			m_markerInfo->setText(QString(T("★ Extrait : %1 s avant et %2 s après, écrit dans %2 s…")).arg(before).arg(after));
		} else {
			m_broadcaster->saveMoment();
			m_markerInfo->setText(QString(T("★ Extrait des %1 dernières secondes en cours d'écriture…")).arg(before));
		}
	} else {
		m_markerInfo->setText(T("Repère posé. Pour un extrait vidéo, lancez le direct ou l'enregistrement."));
	}
}

void RegieWindow::playReplay()
{
	QString err;
	if (!m_replay->play(&err))
		m_markerInfo->setText(err);
	else if (m_replay->playing())
		m_markerInfo->setText(QString(T("⟲ Ralenti : %1 s à %2 %, retour automatique au plan."))
					      .arg(m_replay->seconds())
					      .arg(m_replay->speedPercent()));
}

void RegieWindow::detectApplause()
{
	// Two averages of the programme sound: a short one (half a second) and a
	// long one (the room, about twenty seconds). Applause, cheers or a choir
	// that rises make the short one jump well above the long one.
	const double db = std::clamp(double(m_mixer->masterPeakDb()), -60.0, 0.0);
	m_shortDb += (db - m_shortDb) * 0.2;
	m_longDb += (db - m_longDb) * 0.006;
	if (!appsettings::get("moments/auto", false).toBool() || !m_broadcaster->momentsReady()) {
		m_loudSince = -1;
		return;
	}
	const qint64 now = m_studio->sessionMs();
	const bool loud = m_shortDb > -22 && m_shortDb > m_longDb + 7;
	if (!loud) {
		m_loudSince = -1;
		return;
	}
	if (m_loudSince < 0)
		m_loudSince = now;
	// 1.5 s of burst, and not twice for the same applause (45 s apart).
	if (now - m_loudSince >= 1500 && now - m_lastMomentMs > 45000) {
		m_loudSince = -1;
		highlight(true);
	}
}

void RegieWindow::collectLines()
{
	const auto &list = m_moments->list();
	for (int i = 0; i < list.size(); ++i) {
		const Moment &m = list[i];
		if (m.sessionFrom < 0 || !m.lines.isEmpty() || m.path.isEmpty())
			continue;
		QVector<Moment::Line> lines;
		qint64 prevEnd = m.sessionFrom;
		for (const auto &sp : std::as_const(m_spoken)) {
			// Each line arrives when spoken: about 0.4 s a word before it.
			const int words = int(sp.second.split(' ', Qt::SkipEmptyParts).size());
			const qint64 end = sp.first, start = std::max(prevEnd, end - 400 - words * 380);
			prevEnd = end;
			if (end <= m.sessionFrom || start >= m.sessionTo)
				continue;
			lines.push_back({std::max<qint64>(0, start - m.sessionFrom), std::min(end, m.sessionTo) - m.sessionFrom,
					 sp.second});
		}
		if (!lines.isEmpty())
			m_moments->setLines(i, lines);
		break; // the newest clip only
	}
}

void RegieWindow::openSubtitles()
{
	SubtitlesDialog dlg(m_transcriber, &m_subtitlesOnAir, this);
	dlg.exec();
	if (!m_subtitlesOnAir)
		showSubtitle(QString(), true);
}

void RegieWindow::showSubtitle(const QString &text, bool final)
{
	// The habillage "Sous-titres" graphic shows the sentence being spoken.
	const auto &list = m_habillage->graphics();
	int i = -1;
	for (int k = 0; k < list.size() && i < 0; ++k)
		if (list[k].kind == GraphicKind::Subtitle)
			i = k;
	if (i < 0) {
		if (text.isEmpty() || !m_subtitlesOnAir)
			return;
		m_habillage->add(Habillage::example(GraphicKind::Subtitle));
		i = int(m_habillage->graphics().size()) - 1;
	}
	if (!m_subtitlesOnAir || !m_transcriber->running()) {
		if (m_habillage->graphics()[i].onAir)
			m_habillage->setOnAir(i, false);
		return;
	}
	if (text.isEmpty()) {
		Q_UNUSED(final);
		return; // keep the last sentence until the next one starts
	}
	Graphic g = m_habillage->graphics()[i];
	g.text = text;
	g.tag = m_transcriber->translate() ? "EN" : m_transcriber->language().toUpper();
	m_habillage->update(i, g);
	if (!m_habillage->graphics()[i].onAir)
		m_habillage->setOnAir(i, true);
}

void RegieWindow::writeMarkers()
{
	QJsonArray arr;
	QVector<edit::Repere> chapters;
	for (const Marker &m : m_studio->markers())
		if (m.msFromStart >= m_recStartMs) {
			const QString kind = m.kind == Marker::Highlight ? "moment" : m.kind == Marker::Cut ? "couper" : "chapitre";
			arr.append(QJsonObject{{"kind", kind},
					       {"ms", double(m.msFromStart - m_recStartMs)},
					       {"shot", m.shot},
					       {"titre", m.title}});
			if (m.kind == Marker::Chapter)
				chapters.push_back({m.msFromStart - m_recStartMs, kind, m.title});
		}
	const QFileInfo fi(m_recFile);
	const QString base = fi.absolutePath() + "/" + fi.completeBaseName();
	QFile f(base + ".reperes.json");
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(QJsonObject{{"reperes", arr}}).toJson());
	// YouTube chapters, ready to paste in the description.
	if (!chapters.isEmpty()) {
		QFile c(base + T(".chapitres.txt"));
		if (c.open(QIODevice::WriteOnly | QIODevice::Text))
			c.write(edit::youtubeChapters(chapters).toUtf8() + "\n");
	}
}

void RegieWindow::openGuests()
{
	if (!GuestHub::instance())
		return;
	GuestsDialog dlg(m_studio, GuestHub::instance(), this);
	dlg.exec();
}

void RegieWindow::openScripts()
{
	ScriptsDialog dlg(m_scripts, this);
	dlg.exec();
}

void RegieWindow::openChat()
{
	// Stays open beside the régie while the live goes on.
	if (!m_chatDialog) {
		m_chatDialog = new ChatDialog(m_chat, m_habillage, this);
		m_chatDialog->setAttribute(Qt::WA_DeleteOnClose);
	}
	m_chatDialog->show();
	m_chatDialog->raise();
	m_chatDialog->activateWindow();
}

void RegieWindow::openRemote()
{
	QDialog dlg(this);
	dlg.setWindowTitle(T("Télécommande"));
	dlg.setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#pin { font-family: "Sora"; font-size: 34px; font-weight: 600; letter-spacing: 8px; }
QLabel#muted { color: #8A95C9; font-size: 12px; }
QLabel#link { color: #7EA6FF; font-size: 13px; }
)");
	auto *v = new QVBoxLayout(&dlg);
	v->setContentsMargins(28, 24, 28, 24);
	v->setSpacing(12);
	auto label = [](const QString &t, const char *name) {
		auto *l = new QLabel(t);
		l->setObjectName(name);
		l->setWordWrap(true);
		return l;
	};
	v->addWidget(label(T("Télécommande"), "h1"));
	v->addWidget(label(T("Scannez le QR code avec un téléphone ou une tablette, sur n'importe quel réseau : le même "
			     "Wi-Fi, un autre Wi-Fi ou la 4G. Images des caméras, switch, son de chaque micro, caméras "
			     "PTZ, habillage, enregistrement et direct, au bout des doigts."),
			   "muted"));
	auto *on = new QCheckBox(T("Activer la télécommande"));
	on->setChecked(m_remote->enabled());
	v->addWidget(on);
	auto *body = new QWidget;
	auto *hb = new QHBoxLayout(body);
	hb->setContentsMargins(0, 8, 0, 0);
	hb->setSpacing(22);
	auto *qr = new QLabel;
	hb->addWidget(qr, 0, Qt::AlignTop);
	auto *right = new QVBoxLayout;
	right->addWidget(label(T("CODE"), "muted"));
	auto *pin = label(QString(), "pin");
	right->addWidget(pin);
	auto *link = label(QString(), "link");
	link->setTextInteractionFlags(Qt::TextSelectableByMouse);
	right->addWidget(link);
	auto *buttons = new QHBoxLayout;
	auto *copy = new QPushButton(T("Copier le lien"));
	copy->setObjectName("pill");
	auto *renew = new QPushButton(T("Nouveau code"));
	renew->setObjectName("pill");
	buttons->addWidget(copy);
	buttons->addWidget(renew);
	buttons->addStretch();
	right->addLayout(buttons);
	right->addSpacing(8);
	right->addWidget(label(T("Stream Deck, Companion ou tout boîtier : faites-lui appeler ces adresses (action « requête "
				 "web » ou « HTTP GET ») :"),
			       "muted"));
	auto *api = label(QString(), "muted");
	api->setTextInteractionFlags(Qt::TextSelectableByMouse);
	right->addWidget(api);
	right->addStretch();
	hb->addLayout(right, 1);
	v->addWidget(body);
	auto refresh = [this, qr, pin, link, api, body] {
		body->setVisible(m_remote->enabled());
		const QString url = m_remote->url();
		// With the link by Internet on, its QR code (below) works everywhere: one code to scan.
		qr->setVisible(!m_remote->link()->enabled());
		qr->setPixmap(QPixmap::fromImage(qrImage(url, 200)));
		pin->setText(m_remote->pin());
		link->setText(url);
		const QString base = url.section('/', 0, 2) + "/api/";
		const QString k = "?pin=" + m_remote->pin();
		api->setText(base + "cut" + k + "\n" + base + "auto" + k + "\n" + base + "plan/1" + k + T("   (plan 1 à l'antenne)") +
			     "\n" + base + "apercu/2" + k + "\n" + base + "graphique/1" + k + T("   (afficher / retirer)") + "\n" +
			     base + "enregistrer" + k + "\n" + base + "marqueur" + k + "\n" + base + "son/1/muet" + k +
			     T("   (couper / remettre le micro 1)") + "\n" + base + "son/1/volume/-6" + k + "\n" + base +
			     "direct/demarrer" + k + "\n" + base + "direct/arreter" + k + "\n" + base + "ptz/1/position/2" + k);
	};
	refresh();
	connect(on, &QCheckBox::toggled, &dlg, [this, on, refresh, &dlg](bool c) {
		QString why;
		if (!m_remote->setEnabled(c, &why)) {
			on->setChecked(false);
			QMessageBox::information(&dlg, T("Télécommande"),
						 T("Le port 8788 est déjà pris sur cet ordinateur : ") + why);
		}
		refresh();
		dlg.adjustSize();
	});
	connect(copy, &QPushButton::clicked, &dlg, [this] { QGuiApplication::clipboard()->setText(m_remote->url()); });

	// The same régie de poche from anywhere: 4G, another Wi-Fi.
	RemoteLink *net = m_remote->link();
	auto *netOn = new QCheckBox(T("Partout : autre Wi-Fi ou 4G (par Internet)"));
	netOn->setChecked(net->enabled());
	v->addSpacing(6);
	v->addWidget(netOn);
	auto *netBody = new QWidget;
	auto *nb = new QHBoxLayout(netBody);
	nb->setContentsMargins(0, 8, 0, 0);
	nb->setSpacing(22);
	auto *netQr = new QLabel;
	nb->addWidget(netQr, 0, Qt::AlignTop);
	auto *netRight = new QVBoxLayout;
	netRight->addWidget(label(T("Ce QR code marche partout : même Wi-Fi, autre Wi-Fi ou 4G, à l'autre bout de la ville "
				    "ou du pays. Le téléphone passe par notre relais sécurisé, puis se relie à la régie. "
				    "Le même code est demandé. L'ordinateur et le téléphone ont seulement besoin d'Internet."),
				  "muted"));
	auto *netState = label(QString(), "muted");
	netRight->addWidget(netState);
	auto *netLink = label(QString(), "link");
	netLink->setTextInteractionFlags(Qt::TextSelectableByMouse);
	netRight->addWidget(netLink);
	auto *netButtons = new QHBoxLayout;
	auto *netCopy = new QPushButton(T("Copier le lien 4G"));
	netCopy->setObjectName("pill");
	auto *netRenew = new QPushButton(T("Nouveau lien"));
	netRenew->setObjectName("pill");
	netRenew->setToolTip(T("Les anciens liens ne marchent plus."));
	netButtons->addWidget(netCopy);
	netButtons->addWidget(netRenew);
	netButtons->addStretch();
	netRight->addLayout(netButtons);
	netRight->addStretch();
	nb->addLayout(netRight, 1);
	v->addWidget(netBody);
	auto netRefresh = [this, net, netOn, netBody, netQr, netLink, netState] {
		netOn->setVisible(m_remote->enabled());
		netBody->setVisible(net->enabled() && m_remote->enabled());
		const QString l = net->link(m_remote->pin());
		netQr->setPixmap(QPixmap::fromImage(qrImage(l, 200)));
		netLink->setText(l);
		const int n = net->phones();
		QString st = n == 0 ? T("En attente d'un téléphone…")
			     : n == 1 ? T("1 téléphone relié par Internet.")
				      : QString(T("%1 téléphones reliés par Internet.")).arg(n);
		if (GuestHub::instance() && !GuestHub::instance()->hasTurn())
			st += "\n" + T("Relais entre réseaux pas encore activé : certains réseaux mobiles ou d'entreprise "
					"peuvent bloquer la liaison.");
		netState->setText(st);
	};
	netRefresh();
	connect(net, &RemoteLink::changed, &dlg, netRefresh);
	connect(netOn, &QCheckBox::toggled, &dlg, [net, refresh, netRefresh, &dlg](bool c) {
		net->setEnabled(c);
		refresh();
		netRefresh();
		dlg.adjustSize();
	});
	connect(on, &QCheckBox::toggled, &dlg, [netRefresh, &dlg] {
		netRefresh();
		dlg.adjustSize();
	});
	connect(netCopy, &QPushButton::clicked, &dlg,
		[this, net] { QGuiApplication::clipboard()->setText(net->link(m_remote->pin())); });
	connect(netRenew, &QPushButton::clicked, &dlg, [net, netRefresh] {
		net->newRoom();
		netRefresh();
	});
	connect(renew, &QPushButton::clicked, &dlg, [this, refresh, netRefresh] {
		m_remote->newPin();
		refresh();
		netRefresh();
	});
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
	v->addWidget(close, 0, Qt::AlignRight);
	dlg.exec();
}

void RegieWindow::openMontage()
{
	// While recording: edit what is already recorded, the régie stays usable.
	if (m_broadcaster->recording()) {
		QMessageBox box(this);
		box.setWindowTitle(T("Studio de montage"));
		box.setText(T("L'enregistrement continue. Ouvrir ce qui est déjà enregistré pour commencer le montage ? "
			      "« Actualiser le direct » ajoutera la suite."));
		QPushButton *yes = box.addButton(T("Monter le direct en cours"), QMessageBox::AcceptRole);
		box.addButton(T("Mon dernier projet"), QMessageBox::RejectRole);
		box.exec();
		if (box.clickedButton() == yes) {
			openRecordingInMontage(m_broadcaster->lastRecording());
			return;
		}
	}
	// A finished recording since the app started: offer to edit it.
	const QString rec = m_broadcaster->recording() ? QString() : m_broadcaster->lastRecording();
	if (!rec.isEmpty() && QFileInfo::exists(rec)) {
		QMessageBox box(this);
		box.setWindowTitle(T("Studio de montage"));
		box.setText(QString(T("Ouvrir l'enregistrement « %1 » avec ses repères et ses sous-titres ?"))
				    .arg(QFileInfo(rec).fileName()));
		QPushButton *yes = box.addButton(T("Ouvrir l'enregistrement"), QMessageBox::AcceptRole);
		box.addButton(T("Mon dernier projet"), QMessageBox::RejectRole);
		box.exec();
		if (box.clickedButton() == yes) {
			openRecordingInMontage(rec);
			return;
		}
	}
	showMontage(QString());
}

// The editing studio in its own window: the régie keeps running beside it.
void RegieWindow::showMontage(const QString &project)
{
	if (m_montageWin)
		m_montageWin->close(); // saves, then deletes itself
	m_montageWin = new StudioMontage(nullptr, project);
	m_montageWin->setAttribute(Qt::WA_DeleteOnClose);
	m_montageWin->setModal(false);
	m_montageWin->show();
	m_montageWin->raise();
}

void RegieWindow::openRecordingInMontage(const QString &rec)
{
	const QFileInfo fi(rec);
	const QString project = fi.absolutePath() + "/" + fi.completeBaseName() + ".studiomontage";
	if (!QFileInfo::exists(project)) {
		QString err;
		const edit::Project p = edit::fromRecording(rec, &err);
		if (p.clips.isEmpty() || !p.save(project)) {
			QMessageBox::warning(this, T("Studio de montage"),
					     QString(T("L'enregistrement ne peut pas être ouvert : %1")).arg(err));
			return;
		}
	} else {
		// Already edited: keep the work, refresh the markers written since.
		bool ok = false;
		edit::Project p = edit::Project::load(project, &ok);
		if (ok) {
			if (p.recording.isEmpty())
				p.recording = rec;
			edit::refreshFromRecording(p); // the end of the live, markers written since
			p.save(project);
		}
	}
	showMontage(project);
}

void RegieWindow::openReperes()
{
	const QString rec = m_broadcaster->recording() ? QString() : m_broadcaster->lastRecording();
	std::function<void()> open;
	if (!rec.isEmpty() && QFileInfo::exists(rec))
		open = [this, rec] { openRecordingInMontage(rec); };
	ReperesDialog dlg(m_studio, m_recFile.isEmpty() && rec.isEmpty() ? 0 : m_recStartMs, open, this);
	dlg.exec();
}

void RegieWindow::openPtz()
{
	PtzDialog dlg(m_studio, this);
	dlg.exec();
}

void RegieWindow::openMoments()
{
	MomentsDialog dlg(m_moments, m_broadcaster, this);
	dlg.exec();
}

void RegieWindow::openDiffusion()
{
	DiffusionDialog dlg(m_broadcaster, this);
	dlg.exec();
	emit m_broadcaster->stateChanged(); // keys typed in the dialog: save them
	refreshStatus();
}

void RegieWindow::toggleRecording()
{
	if (m_broadcaster->recording()) {
		m_broadcaster->stopRecording();
	} else {
		QString err;
		if (!m_broadcaster->startRecording(&err))
			QMessageBox::warning(this, T("Enregistrement"), err);
	}
	refreshStatus();
}

void RegieWindow::keyPressEvent(QKeyEvent *e)
{
	const int k = e->key();
	if (m_director->enabled() && ((k >= Qt::Key_1 && k <= Qt::Key_9) || k == Qt::Key_Space || k == Qt::Key_Return ||
				      k == Qt::Key_Enter)) {
		m_director->setEnabled(false); // the director takes back control
	}
	if (k >= Qt::Key_1 && k <= Qt::Key_9) {
		m_studio->setPreview(k - Qt::Key_1);
	} else if (k == Qt::Key_Space) {
		m_studio->cut();
	} else if (k == Qt::Key_Return || k == Qt::Key_Enter) {
		m_studio->autoTransition();
	} else if (k == Qt::Key_M) {
		highlight();
	} else if (k == Qt::Key_E) {
		openMoments();
	} else if (k == Qt::Key_P) {
		openPtz();
	} else if (k == Qt::Key_I) {
		openGuests();
	} else if (k == Qt::Key_T && !(e->modifiers() & Qt::ShiftModifier)) {
		openRemote();
	} else if (k == Qt::Key_L) {
		openChat();
	} else if (k == Qt::Key_J) {
		openScripts();
	} else if (k == Qt::Key_F) {
		openMontage();
	} else if (k == Qt::Key_S) {
		openSubtitles();
	} else if (k == Qt::Key_U) {
		DirectorRulesDialog dlg(m_director, m_mixer, m_studio, this);
		dlg.exec();
	} else if (k == Qt::Key_X) {
		m_studio->addMarker(Marker::Cut);
	} else if (k == Qt::Key_B) {
		playReplay();
	} else if (k == Qt::Key_N) {
		m_studio->addMarker(Marker::Chapter);
	} else if (k == Qt::Key_G) {
		openReperes();
	} else if (k == Qt::Key_A && (e->modifiers() & Qt::ShiftModifier)) {
		openSources();
	} else if (k == Qt::Key_A) {
		openAddSource();
	} else if (k == Qt::Key_Q) {
		openSceneEditor(m_studio->preview());
	} else if (k == Qt::Key_T && (e->modifiers() & Qt::ShiftModifier)) {
		openTransitions(-1);
	} else if (k == Qt::Key_C) {
		openAudioConsole();
	} else if (k == Qt::Key_D) {
		openDiffusion();
	} else if (k == Qt::Key_R) {
		toggleRecording();
	} else if (k == Qt::Key_K) {
		openCompose();
	} else if (k == Qt::Key_H) {
		openHabillage();
	} else if (k == Qt::Key_W) {
		toggleMultiview();
	} else if (k == Qt::Key_O) {
		openModes();
	} else if (k == Qt::Key_Comma) {
		openSettings();
	} else if (k == Qt::Key_Right) {
		m_habillage->stepVerse(1);
	} else if (k == Qt::Key_Left) {
		m_habillage->stepVerse(-1);
	} else if (k == Qt::Key_V) {
		openViewEditor(m_studio->preview());
	} else if (k == Qt::Key_Y) {
		openCamerasColor();
	} else {
		QMainWindow::keyPressEvent(e);
	}
}

void RegieWindow::openCamerasColor()
{
	QVector<obs_source_t *> cams;
	for (const Shot &sh : m_studio->shots())
		if (sh.input && !cams.contains(sh.input))
			cams.push_back(sh.input);
	if (cams.isEmpty())
		return;
	CamerasColorDialog dlg(m_engine, cams, this);
	dlg.exec();
}

void RegieWindow::openSubjects()
{
	SubjectDialog dlg(m_studio, m_engine, m_subjects, this);
	dlg.exec();
}

void RegieWindow::onGlobalKey(int id)
{
	if (isActiveWindow() && QApplication::activeModalWidget())
		return; // a dialog of the régie is open: keys belong to it
	if ((id <= 9) && m_director->enabled())
		m_director->setEnabled(false); // the operator takes back control
	if (id == 0)
		m_studio->cut();
	else if (id == 1)
		m_studio->autoTransition();
	else if (id >= 2 && id <= 9)
		m_studio->setPreview(id - 2);
	else if (id == 10)
		m_subjects->setHoldAll(!m_subjects->anyHold());
	else if (id == 11)
		m_subjects->setEnabled(!m_subjects->enabled());
	else if (id == 12)
		m_director->setEnabled(!m_director->enabled());
	else if (id == 13)
		highlight();
	else if (id == 14)
		toggleRecording();
}
