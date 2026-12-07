#include "regiewindow.h"
#include "reperesdialog.h"
#include "welcome.h"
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
#include "core/livechat.h"
#include "core/undo.h"
#include "core/scripts.h"
#include "ui/scriptsdialog.h"
#include <QShortcut>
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
#include "sourcedisplay.h"
#include "theme.h"
#include "vumeter.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QGridLayout>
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
	auto *v = new QVBoxLayout(root);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(14);
	v->addWidget(buildTopBar());

	auto *grid = new QGridLayout;
	grid->setSpacing(14);
	grid->addWidget(buildProgram(), 0, 0, 2, 1);
	grid->addWidget(buildPreview(), 0, 1);
	grid->addWidget(buildDirectorPanel(), 0, 2);
	grid->addWidget(buildTransitionPanel(), 1, 1);
	grid->addWidget(buildAudioPanel(), 1, 2);
	grid->setColumnStretch(0, 62);
	grid->setColumnStretch(1, 19);
	grid->setColumnStretch(2, 19);
	grid->setRowStretch(0, 3);
	grid->setRowStretch(1, 5);
	v->addLayout(grid, 1);

	auto *bar = new ShotBar(studio);
	connect(bar, &ShotBar::addRequested, this, &RegieWindow::openAddSource);
	connect(bar, &ShotBar::composeRequested, this, &RegieWindow::openCompose);
	connect(bar, &ShotBar::frameRequested, this, &RegieWindow::openViewEditor);
	connect(studio, &Studio::shotsChanged, this, [this] {
		rebuildAudio();
		refreshTitles();
	});
	bar->setMinimumHeight(170);
	bar->setMaximumHeight(200);
	v->addWidget(bar);
	setCentralWidget(root);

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
		m_tbar->blockSignals(true);
		m_tbar->setValue(0);
		m_tbar->blockSignals(false);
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
			m_markerInfo->setText(QString(T("★ « %1 » est prêt à poster (touche E)."))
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
	if (!m_ribbon.isNull()) {
		p.setOpacity(0.05);
		const int h = int(height() * 1.1);
		const QPixmap r = m_ribbon.scaledToHeight(h, Qt::SmoothTransformation);
		p.drawPixmap(width() - r.width() + r.width() / 5, -h / 12, r);
	}
}

QWidget *RegieWindow::buildTopBar()
{
	auto *top = new QWidget;
	top->setObjectName("topbar");
	top->setAttribute(Qt::WA_StyledBackground);
	auto *h = new QHBoxLayout(top);
	h->setContentsMargins(14, 8, 14, 8);
	h->setSpacing(10);

	auto *logo = new QLabel;
	logo->setPixmap(QPixmap(":/images/logo_bleu_texteblanc_capsule.png")
				.scaledToHeight(30, Qt::SmoothTransformation));
	h->addWidget(logo);
	h->addSpacing(8);
	h->addWidget(label(T("Nouvelle émission"), "chip"));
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
	h->addWidget(m_modeButton);
	auto *mv = new QPushButton(T("Multiview"));
	mv->setObjectName("modeChip");
	mv->setCursor(Qt::PointingHandCursor);
	mv->setToolTip(T("Tous les plans à la fois, sur cet écran ou un 2e écran (touche W)."));
	connect(mv, &QPushButton::clicked, this, &RegieWindow::toggleMultiview);
	h->addWidget(mv);
	// Shown when a newer version is published.
	auto *update = new QPushButton(T("Nouvelle version"));
	update->setObjectName("modeChip");
	update->setStyleSheet("QPushButton { background: #1A5BFF; color: white; }");
	update->setCursor(Qt::PointingHandCursor);
	update->hide();
	connect(update, &QPushButton::clicked, this,
		[] { QDesktopServices::openUrl(QUrl(updates::downloadPage())); });
	h->addWidget(update);
	QTimer::singleShot(8000, update, [update] {
		updates::check(update, [update](const QString &date) {
			update->setToolTip(QString(T("Une version plus récente est disponible (%1). Cliquez pour la télécharger."))
						   .arg(date));
			update->show();
		});
	});
	h->addStretch();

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
	h->addWidget(m_recChip);
	h->addWidget(m_liveChip);
	auto *vertical = new QPushButton(T("9:16"));
	vertical->setObjectName("topChip");
	vertical->setCursor(Qt::PointingHandCursor);
	vertical->setToolTip(T("Format vertical pour TikTok, Reels et Shorts, en même temps que le 16:9."));
	connect(vertical, &QPushButton::clicked, this, &RegieWindow::openVertical);
	h->addWidget(vertical);
	auto *ptz = new QPushButton(T("PTZ"));
	ptz->setObjectName("topChip");
	ptz->setCursor(Qt::PointingHandCursor);
	ptz->setToolTip(T("Déplacer et zoomer les caméras motorisées, positions mémorisées (touche P)."));
	connect(ptz, &QPushButton::clicked, this, &RegieWindow::openPtz);
	h->addWidget(ptz);
	auto *colours = new QPushButton(T("Couleur caméras"));
	colours->setObjectName("topChip");
	colours->setCursor(Qt::PointingHandCursor);
	colours->setToolTip(T("Régler la couleur et l'ambiance de toutes les caméras d'un coup, en direct (touche Y)."));
	connect(colours, &QPushButton::clicked, this, &RegieWindow::openCamerasColor);
	h->addWidget(colours);
	auto *guestsChip = new QPushButton(T("Invités"));
	guestsChip->setObjectName("topChip");
	guestsChip->setCursor(Qt::PointingHandCursor);
	guestsChip->setToolTip(T("Invités à distance : un lien, ils arrivent depuis leur navigateur (touche I)."));
	connect(guestsChip, &QPushButton::clicked, this, &RegieWindow::openGuests);
	h->addWidget(guestsChip);
	auto *montage = new QPushButton(T("Montage"));
	montage->setObjectName("topChip");
	montage->setCursor(Qt::PointingHandCursor);
	montage->setToolTip(T("Studio de montage : couper, étalonner, exporter un enregistrement (touche F)."));
	connect(montage, &QPushButton::clicked, this, &RegieWindow::openMontage);
	h->addWidget(montage);
	// The programme as a webcam for Zoom, Teams, Meet…
	auto *vcam = new QPushButton(T("Caméra virtuelle"));
	vcam->setObjectName("topChip");
	vcam->setCheckable(true);
	vcam->setCursor(Qt::PointingHandCursor);
	vcam->setToolTip(T("Le programme devient une webcam dans Zoom, Teams, Meet ou WhatsApp."));
	connect(vcam, &QPushButton::clicked, this, [this, vcam](bool on) {
		if (!on) {
			virtualcam::stop();
			vcam->setText(T("Caméra virtuelle"));
			return;
		}
		QString why;
		if (!virtualcam::start(&why)) {
			vcam->setChecked(false);
			QMessageBox::information(this, T("Caméra virtuelle"), why);
			return;
		}
		vcam->setText(T("Caméra virtuelle · active"));
		QMessageBox::information(this, T("Caméra virtuelle"),
					 T("C'est parti. Dans Zoom, Teams ou Meet, choisissez la caméra « OBS Virtual Camera » : "
					   "c'est le programme de StudioSpace."));
	});
	h->addWidget(vcam);
	// The programme out of a Blackmagic card (SDI / HDMI).
	auto *sdi = new QPushButton(T("Sortie SDI"));
	sdi->setObjectName("topChip");
	sdi->setCheckable(true);
	sdi->setCursor(Qt::PointingHandCursor);
	sdi->setToolTip(T("Le programme sort par une carte Blackmagic : grand écran, mélangeur, régie TV."));
	connect(sdi, &QPushButton::clicked, this, [this, sdi](bool on) {
		if (!on) {
			sdiout::stop();
			sdi->setText(T("Sortie SDI"));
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
		sdi->setText(T("Sortie SDI · ") + name);
	});
	h->addWidget(sdi);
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
	h->addWidget(undoBtn);
	h->addWidget(redoBtn);
	m_remote = new Remote(m_studio, m_habillage, m_broadcaster, this);
	auto *remote = new QPushButton(T("Télécommande"));
	remote->setObjectName("topChip");
	remote->setCursor(Qt::PointingHandCursor);
	remote->setToolTip(T("Piloter la régie depuis un téléphone, une tablette ou un Stream Deck (touche T)."));
	connect(remote, &QPushButton::clicked, this, &RegieWindow::openRemote);
	h->addWidget(remote);
	m_scripts = new ScriptHost(m_studio, m_habillage, m_broadcaster, this);
	auto *scripts = new QPushButton(T("Scripts"));
	scripts->setObjectName("topChip");
	scripts->setCursor(Qt::PointingHandCursor);
	scripts->setToolTip(T("Automatiser la régie : compte à rebours, tour des caméras… (touche J)."));
	connect(scripts, &QPushButton::clicked, this, &RegieWindow::openScripts);
	h->addWidget(scripts);
	m_chat = new LiveChat(this);
	auto *chat = new QPushButton(T("Chat"));
	chat->setObjectName("topChip");
	chat->setCursor(Qt::PointingHandCursor);
	chat->setToolTip(T("Les commentaires YouTube et Facebook du direct, et les afficher à l'écran (touche L)."));
	connect(chat, &QPushButton::clicked, this, &RegieWindow::openChat);
	connect(m_chat, &LiveChat::changed, chat, [this, chat] {
		chat->setText(m_chat->running() ? QString(T("Chat · %1")).arg(m_chat->messages().size()) : T("Chat"));
	});
	h->addWidget(chat);
	if (GuestHub *hub = GuestHub::instance())
		connect(hub, &GuestHub::changed, guestsChip, [guestsChip, hub] {
			int on = 0;
			for (const auto &g : hub->guests())
				on += g.state == GuestHub::Connected;
			guestsChip->setText(on ? QString(T("Invités · %1 en ligne")).arg(on) : T("Invités"));
		});
	h->addStretch();

	m_engineChip = label("", "chip");
	m_engineChip->setToolTip(T("Temps de calcul d'une image par le moteur."));
	m_diskChip = label("", "chip");
	m_clockChip = label("", "chip");
	h->addWidget(m_engineChip);
	h->addWidget(m_diskChip);
	auto *settings = new QPushButton(T("Réglages"));
	settings->setObjectName("topChip");
	settings->setCursor(Qt::PointingHandCursor);
	settings->setToolTip(T("Langue, format de l'image, téléphones, raccourcis (touche ,)."));
	connect(settings, &QPushButton::clicked, this, &RegieWindow::openSettings);
	h->addWidget(settings);
	h->addWidget(m_clockChip);
	return top;
}

QWidget *RegieWindow::buildProgram()
{
	auto *f = new QFrame;
	f->setObjectName("programFrame");
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(10, 10, 10, 10);
	v->setSpacing(8);
	auto *head = new QHBoxLayout;
	head->addWidget(label(T("●  PROGRAMME"), "programBadge"));
	head->addStretch();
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
	v->addLayout(head);
	m_previewDisplay = new SourceDisplay;
	v->addWidget(m_previewDisplay, 1);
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

QWidget *RegieWindow::buildDirectorPanel()
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(12);

	auto *p = panel();
	auto *pv = new QVBoxLayout(p);
	pv->setContentsMargins(16, 14, 16, 14);
	auto *head = new QHBoxLayout;
	head->addWidget(label(T("RÉALISATEUR AUTO"), "eyebrow"));
	head->addStretch();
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
	head->addWidget(m_directorToggle);
	pv->addLayout(head);
	m_directorInfo = label(T("Celui qui parle passe à l'antenne, un plan large quand plusieurs parlent."), "muted");
	m_directorInfo->setWordWrap(true);
	pv->addWidget(m_directorInfo);
	pv->addStretch();
	auto *aiRow = new QHBoxLayout;
	auto *rules = new QPushButton(T("Règles  (U)"));
	rules->setObjectName("markerAlt");
	rules->setCursor(Qt::PointingHandCursor);
	connect(rules, &QPushButton::clicked, this, [this] {
		DirectorRulesDialog dlg(m_director, m_mixer, m_studio, this);
		dlg.exec();
	});
	auto *subs = new QPushButton(T("Sous-titres"));
	subs->setObjectName("markerAlt");
	subs->setCursor(Qt::PointingHandCursor);
	subs->setToolTip(T("Sous-titres en direct (touche S)"));
	connect(subs, &QPushButton::clicked, this, &RegieWindow::openSubtitles);
	aiRow->addWidget(rules);
	aiRow->addWidget(subs);
	aiRow->addStretch();
	pv->addLayout(aiRow);
	v->addWidget(p, 1);

	auto *row = new QHBoxLayout;
	row->setSpacing(10);
	auto *hi = new QPushButton(T("★  Moment fort"));
	hi->setObjectName("marker");
	hi->setToolTip(T("Raccourci : M. Pendant le direct ou l'enregistrement, les dernières secondes deviennent un "
			 "extrait prêt à poster."));
	auto *cutm = new QPushButton(T("✂  À couper"));
	cutm->setObjectName("markerAlt");
	cutm->setToolTip(T("Raccourci : X. Marque un passage à retirer au montage."));
	connect(hi, &QPushButton::clicked, this, &RegieWindow::highlight);
	connect(cutm, &QPushButton::clicked, this, [this] { m_studio->addMarker(Marker::Cut); });
	auto *chap = new QPushButton(T("▣  Chapitre"));
	chap->setObjectName("markerAlt");
	chap->setToolTip(T("Raccourci : N. Début d'un chapitre (chapitres YouTube, montage)."));
	connect(chap, &QPushButton::clicked, this, [this] { m_studio->addMarker(Marker::Chapter); });
	auto *list = new QPushButton(T("Repères"));
	list->setObjectName("markerAlt");
	list->setCursor(Qt::PointingHandCursor);
	list->setToolTip(T("Tous les repères du direct, à nommer (touche G)."));
	connect(list, &QPushButton::clicked, this, &RegieWindow::openReperes);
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
		menu.exec(replayMenu->mapToGlobal(QPoint(0, replayMenu->height())));
	});
	connect(m_replay, &Replay::changed, replay, [this, replay] {
		replay->setText(m_replay->playing() ? T("⟲  Retour au direct") : T("⟲  Ralenti"));
	});
	row->addWidget(hi);
	row->addWidget(replay);
	row->addWidget(replayMenu);
	row->addWidget(cutm);
	row->addWidget(chap);
	row->addWidget(list);
	m_momentsButton = new QPushButton(T("Extraits"));
	m_momentsButton->setObjectName("markerAlt");
	m_momentsButton->setCursor(Qt::PointingHandCursor);
	m_momentsButton->setToolTip(T("Les extraits prêts à poster (touche E)."));
	connect(m_momentsButton, &QPushButton::clicked, this, &RegieWindow::openMoments);
	row->addWidget(m_momentsButton);
	v->addLayout(row);
	m_markerInfo = label(T("Aucun repère pour l'instant"), "muted");
	v->addWidget(m_markerInfo);
	return w;
}

QWidget *RegieWindow::buildTransitionPanel()
{
	auto *p = panel();
	auto *v = new QVBoxLayout(p);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(12);
	v->addWidget(label(T("TRANSITION"), "eyebrow"));

	auto *row = new QHBoxLayout;
	row->setSpacing(10);
	auto *cut = new QPushButton(T("COUPER"));
	cut->setObjectName("cutButton");
	cut->setToolTip(T("Raccourci : Espace"));
	auto *autoB = new QPushButton(T("AUTO"));
	autoB->setObjectName("autoButton");
	autoB->setToolTip(T("Raccourci : Entrée"));
	connect(cut, &QPushButton::clicked, m_studio, &Studio::cut);
	connect(autoB, &QPushButton::clicked, m_studio, &Studio::autoTransition);
	row->addWidget(cut);
	row->addWidget(autoB);
	v->addLayout(row);

	m_tbar = new QSlider(Qt::Horizontal);
	m_tbar->setRange(0, 1000);
	m_tbar->setToolTip(T("Glissez pour faire la transition à la main."));
	connect(m_tbar, &QSlider::valueChanged, this, [this](int val) { m_studio->setTBar(val / 1000.0); });
	v->addWidget(m_tbar);

	auto *kinds = new QGridLayout;
	kinds->setSpacing(8);
	auto *group = new QButtonGroup(p);
	const auto list = Studio::transitionKinds();
	for (int i = 0; i < list.size(); ++i) {
		auto *b = new QPushButton(list[i].label);
		b->setObjectName("pill");
		b->setCheckable(true);
		b->setChecked(list[i].id == m_studio->transitionId());
		b->setCursor(Qt::PointingHandCursor);
		const QString id = list[i].id;
		if (id == Studio::kStinger) {
			b->setToolTip(T("Une courte vidéo (votre logo animé) couvre le changement de plan. "
					"Clic droit pour changer de vidéo."));
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			auto choose = [this, b] {
				const QString f = QFileDialog::getOpenFileName(
					this, T("Vidéo de transition"), {},
					T("Vidéos avec transparence (*.webm *.mov *.mp4 *.mkv)"));
				if (f.isEmpty()) {
					b->setChecked(m_studio->transitionId() == Studio::kStinger);
					return;
				}
				bool ok = false;
				const int ms = QInputDialog::getInt(this, T("Vidéo de transition"),
								    T("À quel moment de la vidéo le plan change (millisecondes) ?"),
								    m_studio->stingerPointMs(), 0, 10000, 50, &ok);
				m_studio->setStinger(f, ok ? ms : m_studio->stingerPointMs());
			};
			connect(b, &QPushButton::customContextMenuRequested, this, choose);
			connect(b, &QPushButton::clicked, this, [this, choose] {
				if (m_studio->stingerFile().isEmpty())
					choose();
				else
					m_studio->setTransition(Studio::kStinger);
			});
		} else {
			connect(b, &QPushButton::clicked, m_studio, [this, id] { m_studio->setTransition(id); });
		}
		group->addButton(b);
		m_kindButtons.append({id, b});
		kinds->addWidget(b, i / 3, i % 3);
	}
	v->addLayout(kinds);

	auto *dur = new QHBoxLayout;
	dur->addWidget(label(T("Durée"), "muted"));
	auto *durSlider = new QSlider(Qt::Horizontal);
	m_durSlider = durSlider;
	durSlider->setRange(2, 30); // tenths of a second
	durSlider->setValue(m_studio->durationMs() / 100);
	auto *durLabel = label(QString("%1 s").arg(m_studio->durationMs() / 1000.0, 0, 'f', 1), "muted");
	connect(durSlider, &QSlider::valueChanged, this, [this, durLabel](int d) {
		m_studio->setDurationMs(d * 100);
		durLabel->setText(QString("%1 s").arg(d / 10.0, 0, 'f', 1));
	});
	m_durLabel = durLabel;
	dur->addWidget(durSlider, 1);
	dur->addWidget(durLabel);
	v->addLayout(dur);

	// Habillage: one click puts a graphic on air or takes it off.
	v->addSpacing(6);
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
	return p;
}

QWidget *RegieWindow::buildAudioPanel()
{
	auto *p = panel();
	auto *v = new QVBoxLayout(p);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(10);
	v->addWidget(label(T("AUDIO"), "eyebrow"));

	m_meters = new QHBoxLayout;
	m_meters->setSpacing(6);
	v->addLayout(m_meters, 1);
	rebuildAudio();
	connect(m_mixer, &AudioMixer::changed, this, &RegieWindow::rebuildAudio);
	auto *open = new QPushButton(T("Ouvrir la console  ·  C"));
	open->setObjectName("pill");
	open->setCursor(Qt::PointingHandCursor);
	connect(open, &QPushButton::clicked, this, &RegieWindow::openAudioConsole);
	v->addWidget(open);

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
	auto column = [this](VuMeter *m, const QString &text, bool strong) {
		auto *col = new QWidget;
		auto *cl = new QVBoxLayout(col);
		cl->setContentsMargins(0, 0, 0, 0);
		cl->setSpacing(6);
		cl->addWidget(m, 1, Qt::AlignHCenter);
		auto *name = label(text, strong ? "eyebrow" : "muted");
		name->setAlignment(Qt::AlignHCenter);
		name->setStyleSheet(strong ? "font-size:9px;" : "font-size:10px;");
		cl->addWidget(name);
		m_meters->addWidget(col);
	};
	const auto strips = m_mixer->strips();
	int shown = 0;
	for (const AudioMixer::Strip &s : strips) {
		if (shown++ >= 5)
			break;
		auto *m = new VuMeter;
		m->attach(s.source);
		QString n = s.name;
		if (n.size() > 9)
			n = n.left(8) + "…";
		column(m, n, false);
	}
	if (!shown)
		m_meters->addWidget(label(T("Aucun son pour l'instant"), "muted"));
	m_meters->addStretch();
	m_masterMeter = new VuMeter;
	column(m_masterMeter, T("SORTIE"), true);
}

void RegieWindow::openAddSource()
{
	AddSourceDialog dlg(m_studio, this);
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
	m_engineChip->setText(QString(T("Moteur %1 ms")).arg(s.frameTimeMs, 0, 'f', 1));
	QStorageInfo disk(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
	if (!disk.isValid())
		disk = QStorageInfo(QDir::homePath());
	m_diskChip->setText(QString(T("Disque %1 Go")).arg(disk.bytesAvailable() / 1e9, 0, 'f', 0));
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
	chip(m_liveChip, T("●  EN DIRECT  ") + hms(m_broadcaster->streamMs()), m_broadcaster->streaming());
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
	const int shown = std::min<int>(int(order.size()), 6);
	for (int n = 0; n < shown; ++n) {
		const int i = order[n];
		const Graphic &g = list[i];
		QString text = g.kind == GraphicKind::Subtitle ? g.text : g.title;
		if (g.kind == GraphicKind::Logo || text.isEmpty())
			text = Habillage::kindLabel(g.kind);
		if (text.length() > 16)
			text = text.left(15) + "…";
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
	m_modeButton->setText(T("Mode ") + T(m_modes->current().name) + "  ▾");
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
	v->addWidget(label(T("Scannez le QR code avec un téléphone ou une tablette branchés sur le même Wi-Fi que la "
			     "régie : plans, CUT, AUTO, habillage et enregistrement au bout des doigts."),
			   "muted"));
	auto *on = new QCheckBox(T("Activer la télécommande sur le réseau local"));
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
		qr->setPixmap(QPixmap::fromImage(qrImage(url, 200)));
		pin->setText(m_remote->pin());
		link->setText(url);
		const QString base = url.section('/', 0, 2) + "/api/";
		const QString k = "?pin=" + m_remote->pin();
		api->setText(base + "cut" + k + "\n" + base + "auto" + k + "\n" + base + "plan/1" + k + T("   (plan 1 à l'antenne)") +
			     "\n" + base + "apercu/2" + k + "\n" + base + "graphique/1" + k + T("   (afficher / retirer)") + "\n" +
			     base + "enregistrer" + k + "\n" + base + "marqueur" + k);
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
	connect(renew, &QPushButton::clicked, &dlg, [this, refresh] {
		m_remote->newPin();
		refresh();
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
	} else if (k == Qt::Key_T) {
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
	} else if (k == Qt::Key_A) {
		openAddSource();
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
