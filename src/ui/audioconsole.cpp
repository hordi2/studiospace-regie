#include "audioconsole.h"
#include "i18n.h"
#include "core/audiomixer.h"
#include "core/sourcecatalog.h"
#include "core/deskinput.h"
#include "theme.h"
#include "vumeter.h"
#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include "phoneconnect.h"
#include <QStyle>
#include <QTimer>
#include <QStyle>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	return l;
}

static QString dbText(float db)
{
	if (db <= -60.0f)
		return "−∞ dB";
	QString s = QString::number(db, 'f', 1).replace('.', ',');
	if (db > 0.05f)
		s.prepend('+');
	return s.replace('-', QChar(0x2212)) + " dB";
}

AudioConsole::AudioConsole(AudioMixer *mixer, QWidget *parent) : QDialog(parent), m_mixer(mixer)
{
	setWindowTitle(T("Console audio"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#strip { background: #0D1846; border-radius: 16px; }
QFrame#master { background: #0D1846; border: 2px solid #1A5BFF; border-radius: 16px; }
QLabel#stripName { font-weight: 700; font-size: 13px; }
QLabel#db { font-size: 12px; color: #7EA6FF; }
QSlider::groove:vertical { width: 6px; background: rgba(126,166,255,0.25); border-radius: 3px; }
QSlider::sub-page:vertical { background: rgba(126,166,255,0.25); border-radius: 3px; }
QSlider::add-page:vertical { background: #1A5BFF; border-radius: 3px; }
QSlider::handle:vertical { background: white; height: 12px; width: 28px; margin: 0 -11px; border-radius: 6px; }
QPushButton#mute, QPushButton#listen, QPushButton#fx { background-color: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 11px; padding: 4px 8px; font-weight: 600; font-size: 11px; }
QPushButton#mute:checked { background-color: #FF3D57; border-color: #FF3D57; }
QPushButton#listen:checked { background-color: #7EA6FF; border-color: #7EA6FF; color: #070B24; }
QPushButton#fx:checked { background-color: #1A5BFF; border-color: #1A5BFF; }
QPushButton#track { background-color: transparent; border: 1px dashed rgba(126,166,255,0.45); border-radius: 11px; padding: 4px 8px; font-weight: 600; font-size: 11px; color: #7EA6FF; }
QPushButton#track[on="true"] { background-color: #7EA6FF; border: 1px solid #7EA6FF; color: #070B24; }
QPushButton#remove { background: transparent; border: none; color: rgba(255,255,255,0.45); font-size: 11px; }
QPushButton#remove:hover { color: #FF3D57; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 15px; padding: 7px 16px; font-weight: 700; }
QScrollArea { background: transparent; border: none; }
)");
	resize(1240, 720);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(lbl(T("Console <b>audio</b>"), "h1"));
	head->addStretch();
	head->addWidget(lbl(T("Les micros sont toujours dans le mix · le son d'un plan suit l'image · "
			      "une piste séparée va aussi seule dans l'enregistrement"),
			    "muted"));
	auto *clap = new QPushButton(T("👏 Synchro au clap"));
	clap->setObjectName("pill");
	clap->setCursor(Qt::PointingHandCursor);
	clap->setToolTip(T("Un clap devant la caméra cale le décalage de chaque micro sur l'image."));
	connect(clap, &QPushButton::clicked, this, &AudioConsole::clapWanted);
	head->addWidget(clap);
	root->addLayout(head);

	auto *body = new QHBoxLayout;
	body->setSpacing(14);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *stripsHost = new QWidget;
	stripsHost->setObjectName("stripsHost");
	stripsHost->setStyleSheet("QWidget#stripsHost { background: transparent; }");
	m_strips = new QHBoxLayout(stripsHost);
	m_strips->setContentsMargins(0, 0, 0, 0);
	m_strips->setSpacing(10);
	scroll->setWidget(stripsHost);
	body->addWidget(scroll, 1);

	// Master strip: what goes to the stream and the recording.
	auto *master = new QFrame;
	master->setObjectName("master");
	master->setFixedWidth(150);
	auto *mv = new QVBoxLayout(master);
	mv->setContentsMargins(14, 14, 14, 14);
	mv->addWidget(lbl(T("SORTIE"), "eyebrow"));
	auto *sub = lbl(T("Direct et enregistrement"), "muted");
	sub->setWordWrap(true);
	mv->addWidget(sub);
	m_master = new VuMeter;
	m_master->setMinimumWidth(30);
	mv->addWidget(m_master, 1, Qt::AlignHCenter);
	m_masterDb = lbl(T("−∞ dB"), "db");
	m_masterDb->setAlignment(Qt::AlignHCenter);
	mv->addWidget(m_masterDb);
	body->addWidget(master);
	root->addLayout(body, 1);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] {
		const float db = m_mixer->masterPeakDb();
		m_master->setLevelDb(db);
		m_masterDb->setText(dbText(db) + (db > -1.0f ? "  ⚠" : ""));
	});
	timer->start(50);

	connect(m_mixer, &AudioMixer::changed, this, &AudioConsole::rebuild);
	rebuild();
}

void AudioConsole::rebuild()
{
	while (QLayoutItem *it = m_strips->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	for (const AudioMixer::Strip &s : m_mixer->strips())
		m_strips->addWidget(makeStrip(s.source, s.name, s.kind, s.micIndex));

	auto *add = new QPushButton(T("+\nMicro"));
	add->setObjectName("addTile");
	add->setFixedWidth(120);
	add->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	add->setCursor(Qt::PointingHandCursor);
	connect(add, &QPushButton::clicked, this, &AudioConsole::addMicMenu);
	m_strips->addWidget(add);
	m_strips->addStretch(1);
}

QWidget *AudioConsole::makeStrip(obs_source_t *src, const QString &name, const QString &kind, int micIndex)
{
	auto *f = new QFrame;
	f->setObjectName("strip");
	f->setFixedWidth(150);
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(12, 12, 12, 10);
	v->setSpacing(6);
	auto *n = lbl(name, "stripName");
	n->setToolTip(name);
	v->addWidget(n);
	v->addWidget(lbl(kind, "muted"));

	auto *row = new QHBoxLayout;
	row->setSpacing(10);
	auto *meter = new VuMeter;
	meter->attach(src);
	row->addStretch();
	row->addWidget(meter);
	auto *fader = new QSlider(Qt::Vertical);
	fader->setRange(-600, 100); // tenths of dB
	fader->setValue(int(std::lround(std::max(-60.0f, AudioMixer::volumeDb(src)) * 10)));
	fader->setMinimumHeight(220);
	row->addWidget(fader);
	row->addStretch();
	v->addLayout(row, 1);

	auto *db = lbl(dbText(fader->value() / 10.0f), "db");
	db->setAlignment(Qt::AlignHCenter);
	v->addWidget(db);
	connect(fader, &QSlider::valueChanged, this, [src, db](int t) {
		AudioMixer::setVolumeDb(src, t / 10.0f);
		db->setText(dbText(t / 10.0f));
	});

	auto *btns = new QHBoxLayout;
	btns->setSpacing(6);
	auto *mute = new QPushButton(T("Muet"));
	mute->setObjectName("mute");
	mute->setCheckable(true);
	mute->setChecked(obs_source_muted(src));
	connect(mute, &QPushButton::toggled, this, [src](bool on) { obs_source_set_muted(src, on); });
	auto *listen = new QPushButton(T("Écoute"));
	listen->setObjectName("listen");
	listen->setCheckable(true);
	listen->setChecked(AudioMixer::listening(src));
	listen->setToolTip(T("Entendre cette piste dans le casque de la régie"));
	connect(listen, &QPushButton::toggled, this, [src](bool on) { AudioMixer::setListening(src, on); });
	btns->addWidget(mute);
	btns->addWidget(listen);
	v->addLayout(btns);

	// Like OBS « Propriétés audio avancées »: mono, balance, and a priority voice.
	auto *btns2 = new QHBoxLayout;
	btns2->setSpacing(6);
	auto *monoB = new QPushButton(T("Mono"));
	monoB->setObjectName("listen");
	monoB->setCheckable(true);
	monoB->setChecked(AudioMixer::mono(src));
	monoB->setToolTip(T("Les deux côtés mélangés en un seul : pour un micro branché sur une seule entrée "
			    "(on l'entend alors des deux côtés)."));
	connect(monoB, &QPushButton::toggled, this, [src](bool on) { AudioMixer::setMono(src, on); });
	auto *prio = new QPushButton(T("Priorité"));
	prio->setObjectName("mute");
	prio->setCheckable(true);
	prio->setChecked(AudioMixer::priority(src));
	prio->setToolTip(T("Quand cette voix parle, tous les autres sons (musique, vidéo, autres micros) baissent tout seuls, "
			   "puis remontent quand elle se tait."));
	connect(prio, &QPushButton::toggled, this, [this, src](bool on) {
		QTimer::singleShot(0, m_mixer, [m = m_mixer, src, on] { m->setPriority(src, on); });
	});
	btns2->addWidget(monoB);
	btns2->addWidget(prio);
	v->addLayout(btns2);
	auto *balRow = new QHBoxLayout;
	balRow->setSpacing(4);
	balRow->addWidget(lbl(T("G"), "muted"));
	auto *bal = new QSlider(Qt::Horizontal);
	bal->setRange(0, 100);
	bal->setValue(int(std::lround(AudioMixer::balance(src) * 100)));
	bal->setToolTip(T("Balance gauche / droite (au milieu par défaut)."));
	connect(bal, &QSlider::valueChanged, this, [src](int x) { AudioMixer::setBalance(src, x / 100.0f); });
	balRow->addWidget(bal, 1);
	balRow->addWidget(lbl(T("D"), "muted"));
	v->addLayout(balRow);

	// The iPhone's microphone: waits until asked, like its camera (core/phonecam.h).
	if (phonecam::isPhone(src)) {
		auto *phone = new QPushButton;
		phone->setObjectName("track");
		phone->setCursor(Qt::PointingHandCursor);
		const auto show = [src, phone] {
			const bool parked = phonecam::isParked(src);
			phone->setText(parked ? T("iPhone en attente · Connecter") : T("iPhone connecté · Libérer"));
			phone->setProperty("on", !parked);
			phone->setToolTip(parked ? T("Le micro de l'iPhone ne sert que quand vous cliquez ici, ou quand vous connectez sa caméra.")
						 : T("S'il s'éloigne, l'iPhone est libéré tout seul et ne se reconnecte pas sans vous."));
			phone->style()->unpolish(phone);
			phone->style()->polish(phone);
		};
		connect(phone, &QPushButton::clicked, this, [this, src, show] {
			if (phonecam::isParked(src))
				connectPhone(this, src);
			else
				phonecam::park(src);
			show();
		});
		auto *timer = new QTimer(phone);
		connect(timer, &QTimer::timeout, phone, show);
		timer->start(2000);
		show();
		v->addWidget(phone);
	}

	// Separate track in the recording, for editing.
	const int t = AudioMixer::track(src);
	auto *track = new QPushButton(t ? QString(T("Piste séparée %1")).arg(t) : T("Piste : mix seul"));
	track->setObjectName("track");
	track->setProperty("on", t != 0);
	track->setCursor(Qt::PointingHandCursor);
	track->setToolTip(T("Le mix complet est toujours la piste 1 de l'enregistrement. Une piste séparée garde "
			    "aussi cette voix seule, pour le montage."));
	connect(track, &QPushButton::clicked, this, [this, src, track] {
		QMenu menu(this);
		const int cur = AudioMixer::track(src);
		auto *mixOnly = menu.addAction(T("Seulement dans le mix"));
		mixOnly->setCheckable(true);
		mixOnly->setChecked(cur == 0);
		connect(mixOnly, &QAction::triggered, this, [this, src] {
			QTimer::singleShot(0, m_mixer, [m = m_mixer, src] { m->setTrack(src, 0); });
		});
		menu.addSeparator();
		for (int k = 2; k <= AudioMixer::kMaxTrack; ++k) {
			auto *a = menu.addAction(QString(T("Piste séparée %1")).arg(k));
			a->setCheckable(true);
			a->setChecked(cur == k);
			connect(a, &QAction::triggered, this, [this, src, k] {
				QTimer::singleShot(0, m_mixer, [m = m_mixer, src, k] { m->setTrack(src, k); });
			});
		}
		menu.exec(track->mapToGlobal(QPoint(0, track->height() + 2)));
	});
	v->addWidget(track);

	// Sound early or late against the picture (a camera that lags behind the mic).
	auto syncText = [](obs_source_t *s) {
		const int ms = int(obs_source_get_sync_offset(s) / 1000000);
		return ms ? QString(T("Décalage %1 ms")).arg(ms > 0 ? "+" + QString::number(ms) : QString::number(ms))
			  : T("Décalage : aucun");
	};
	auto *sync = new QPushButton(syncText(src));
	sync->setObjectName("track");
	sync->setProperty("on", obs_source_get_sync_offset(src) != 0);
	sync->setCursor(Qt::PointingHandCursor);
	sync->setToolTip(T("Si les lèvres et la voix ne vont pas ensemble : retardez le son (+) quand l'image arrive en retard."));
	connect(sync, &QPushButton::clicked, this, [this, src, sync, syncText] {
		bool ok = false;
		const int cur = int(obs_source_get_sync_offset(src) / 1000000);
		const int ms = QInputDialog::getInt(this, T("Décalage son / image"),
						    T("Retard du son en millisecondes (+ = le son attend l'image) :"), cur,
						    -950, 5000, 10, &ok);
		if (!ok)
			return;
		obs_source_set_sync_offset(src, int64_t(ms) * 1000000);
		sync->setText(syncText(src));
		sync->setProperty("on", ms != 0);
		sync->style()->unpolish(sync);
		sync->style()->polish(sync);
	});
	v->addWidget(sync);

	for (int e = 0; e < AudioMixer::EffectCount; ++e) {
		auto *fx = new QPushButton(AudioMixer::effectLabel(AudioMixer::Effect(e)));
		fx->setObjectName("fx");
		fx->setCheckable(true);
		fx->setChecked(AudioMixer::hasEffect(src, AudioMixer::Effect(e)));
		connect(fx, &QPushButton::toggled, this,
			[src, e](bool on) { AudioMixer::setEffect(src, AudioMixer::Effect(e), on); });
		v->addWidget(fx);
	}
	auto *more = new QPushButton(T("Plus d'effets…"));
	more->setObjectName("fx");
	more->setCursor(Qt::PointingHandCursor);
	connect(more, &QPushButton::clicked, this, [this, src, more] {
		QMenu menu(this);
		for (const auto &e : AudioMixer::extraEffects()) {
			QAction *a = menu.addAction(e.label);
			a->setCheckable(true);
			a->setChecked(AudioMixer::hasExtra(src, e));
			connect(a, &QAction::toggled, this, [src, e](bool on) { AudioMixer::setExtra(src, e, on); });
		}
		menu.addSeparator();
		const auto mine = AudioMixer::vstFilters(src);
		for (obs_source_t *f : mine) {
			QMenu *sub = menu.addMenu(QString::fromUtf8(obs_source_get_name(f)));
			obs_weak_source_t *weak = obs_source_get_weak_source(f);
			sub->addAction(T("Ouvrir la fenêtre du plugin"), this, [weak] {
				if (obs_source_t *x = obs_weak_source_get_source(weak)) {
					AudioMixer::openVst(x);
					obs_source_release(x);
				}
			});
			sub->addAction(T("Retirer ce plugin"), this, [src, weak] {
				if (obs_source_t *x = obs_weak_source_get_source(weak)) {
					obs_source_filter_remove(src, x);
					obs_source_release(x);
				}
			});
			connect(&menu, &QObject::destroyed, [weak] { obs_weak_source_release(weak); });
		}
		QMenu *vst = menu.addMenu(T("Ajouter un plugin VST"));
		const auto plugins = AudioMixer::vstPlugins();
		for (const auto &p : plugins)
			vst->addAction(p.first, this, [this, src, p] {
				if (!AudioMixer::addVst(src, p.first, p.second))
					QMessageBox::information(this, T("Plugin VST"), T("Ce plugin n'a pas pu être chargé."));
			});
		if (plugins.isEmpty()) {
			QAction *none = vst->addAction(T("Aucun plugin VST 2 trouvé sur cet ordinateur"));
			none->setEnabled(false);
		}
		menu.exec(more->mapToGlobal(QPoint(0, more->height())));
	});
	v->addWidget(more);

	if (micIndex >= 0) {
		auto *rm = new QPushButton(T("Retirer le micro"));
		rm->setObjectName("remove");
		rm->setCursor(Qt::PointingHandCursor);
		connect(rm, &QPushButton::clicked, this, [this, micIndex] {
			QTimer::singleShot(0, m_mixer, [m = m_mixer, micIndex] { m->removeMic(micIndex); });
		});
		v->addWidget(rm);
	} else {
		auto *note = lbl(T("Entendu quand le plan est à l'antenne"), "muted");
		note->setStyleSheet("font-size: 10px;");
		note->setWordWrap(true);
		v->addWidget(note);
	}
	return f;
}

void AudioConsole::addMicMenu()
{
	QMenu menu(this);
	// What the computer plays: a video, music, a call (Zoom, WhatsApp…).
	const SourceCategory pc = catalog::computerSoundCategory();
	auto *pcAct = menu.addAction(T("Son de l'ordinateur (vidéos, musique, appel)"), this, [this] {
		if (!m_mixer->addComputerSound())
			QMessageBox::information(this, T("Son de l'ordinateur"),
						 T("Impossible de capter le son de l'ordinateur. Sur Mac, autorisez StudioSpace "
						   "dans Réglages Système › Confidentialité › Enregistrement de l'écran et audio."));
	});
	if (pc.kind == SourceCategory::Unavailable) {
		pcAct->setEnabled(false);
		pcAct->setToolTip(pc.missing);
	}
	// One application only (Spotify, Zoom, the browser), like OBS « Capture audio d'application ».
	const SourceCategory app = catalog::appSoundCategory();
	QMenu *appMenu = menu.addMenu(T("Son d'un seul logiciel (Spotify, Zoom, navigateur…)"));
	if (app.kind == SourceCategory::Unavailable) {
		appMenu->addAction(app.missing)->setEnabled(false);
	} else {
		connect(appMenu, &QMenu::aboutToShow, appMenu, [this, appMenu, app] {
			if (!appMenu->isEmpty())
				return;
			const auto apps = catalog::devices(app);
			for (const SourceDevice &d : apps)
				appMenu->addAction(d.name, this, [this, d] {
					QString name = d.name.section(" - ", 0, 0).section(':', -1).trimmed();
					if (name.isEmpty())
						name = d.name;
					if (name.size() > 28)
						name = name.left(27) + "…";
					if (!m_mixer->addAppSound(name, d.value))
						QMessageBox::information(this, T("Son d'un seul logiciel"),
									 T("Impossible de capter ce logiciel. Sur Mac, autorisez StudioSpace "
									   "dans Réglages Système › Confidentialité › Enregistrement de l'écran et audio."));
				});
			if (apps.isEmpty())
				appMenu->addAction(T("Aucun logiciel ouvert ne fait de son pour l'instant."))->setEnabled(false);
		});
	}
	menu.addSeparator();
	const SourceCategory c = catalog::micCategory();
	const auto list = catalog::devices(c);
	for (const SourceDevice &d : list) {
		menu.addAction(d.name, this, [this, d] {
			QString name = d.name;
			if (name.size() > 28)
				name = name.left(27) + "…";
			m_mixer->addMic(name, d.value);
		});
	}
	if (list.isEmpty()) {
		auto *a = menu.addAction(c.sourceId.isEmpty() ? c.missing : T("Aucun micro trouvé. Branchez-le puis réessayez."));
		a->setEnabled(false);
	}
	// A digital desk: one USB cable, many separate inputs.
	menu.addSeparator();
	QMenu *deskMenu = menu.addMenu(T("Console numérique (plusieurs entrées sur un câble)"));
	const auto desks = desk::devices();
	for (const desk::Device &d : desks)
		deskMenu->addAction(QString(T("%1 · %2 entrées")).arg(d.name).arg(d.channels), this,
				    [this, d] { addDesk(d.name, d.channels); });
	if (desks.isEmpty())
		deskMenu->addAction(T("Aucune console trouvée. Branchez-la en USB puis réessayez."))->setEnabled(false);
	menu.exec(QCursor::pos());
}

void AudioConsole::addDesk(const QString &device, int channels)
{
	QDialog dlg(this);
	dlg.setWindowTitle(T("Console numérique"));
	dlg.setStyleSheet(styleSheet());
	auto *v = new QVBoxLayout(&dlg);
	v->setContentsMargins(22, 18, 22, 18);
	v->setSpacing(12);
	v->addWidget(lbl(QString(T("<b>%1</b>")).arg(device.toHtmlEscaped()), "h1"));
	auto *help = lbl(T("Cochez les entrées branchées. Chacune devient une tranche de la console, avec son "
			   "volume, ses effets et sa piste séparée."),
			 "muted");
	help->setWordWrap(true);
	v->addWidget(help);
	auto *grid = new QGridLayout;
	grid->setSpacing(8);
	QVector<QCheckBox *> boxes;
	for (int i = 0; i < channels; ++i) {
		auto *b = new QCheckBox(QString(T("Entrée %1")).arg(i + 1));
		b->setChecked(i < 8);
		grid->addWidget(b, i / 4, i % 4);
		boxes << b;
	}
	v->addLayout(grid);
	auto *stereo = new QCheckBox(T("Par paires en stéréo (1-2, 3-4…), pour les instruments et la musique"));
	v->addWidget(stereo);
	auto *foot = new QHBoxLayout;
	foot->addStretch();
	auto *cancel = new QPushButton(T("Annuler"));
	cancel->setObjectName("pill");
	auto *ok = new QPushButton(T("Ajouter les entrées"));
	ok->setObjectName("pillPrimary");
	connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
	connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
	foot->addWidget(cancel);
	foot->addWidget(ok);
	v->addLayout(foot);
	if (dlg.exec() != QDialog::Accepted)
		return;
	QVector<int> chosen;
	for (int i = 0; i < boxes.size(); ++i) {
		if (!boxes[i]->isChecked())
			continue;
		if (stereo->isChecked()) {
			const int first = i - i % 2;
			if (!chosen.contains(first))
				chosen << first;
		} else {
			chosen << i;
		}
	}
	m_mixer->addDeskInputs(device, chosen, stereo->isChecked());
}
