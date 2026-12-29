#include "diffusiondialog.h"
#include "core/appsettings.h"
#include "i18n.h"
#include "core/broadcaster.h"
#include "core/nettest.h"
#include <obs.h>
#include "theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

// "4K", "1080p", "720p" or the reframed shape, for a destination's picture.
static QString pictureLabel(const Destination &d, int maxHeight)
{
	if (d.reframed())
		return d.format;
	obs_video_info ovi = {};
	int h = obs_get_video_info(&ovi) ? int(ovi.output_height) : 1080;
	if (maxHeight > 0 && maxHeight < h)
		h = maxHeight;
	return h >= 2160 ? QString("4K") : h >= 1440 ? QString("1440p") : QString("%1p").arg(h);
}

static QString mbps(double kbps) { return QString::number(kbps / 1000.0, 'f', 1) + " Mb/s"; }

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	return l;
}

static QString hms(qint64 ms)
{
	return QTime(0, 0).addMSecs(int(ms)).toString("HH:mm:ss");
}

// Platform badge colours: the charter only (no platform logos).
static QString badgeStyle(const QString &platform)
{
	if (platform == "youtube")
		return "background:#FF3D57;";
	if (platform == "facebook")
		return "background:#1A5BFF;";
	if (platform == "instagram")
		return "background:#7EA6FF; color:#070B24;";
	if (platform == "tiktok")
		return "background:#070B24; border:1px solid #7EA6FF;";
	if (platform == "twitch" || platform == "kick")
		return "background:#3D2BC8;";
	if (platform == "linkedin" || platform == "vimeo")
		return "background:#1240C8;";
	if (platform == "x")
		return "background:#000000; border:1px solid #FFFFFF;";
	return "background:#0D1846; border:1px solid rgba(126,166,255,0.45);";
}

DiffusionDialog::DiffusionDialog(Broadcaster *b, QWidget *parent) : QDialog(parent), m_b(b)
{
	setWindowTitle(T("Diffusion"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#dest { background: #0D1846; border-radius: 16px; }
QLabel#badge { border-radius: 10px; padding: 4px 10px; font-weight: 700; font-size: 12px; }
QLineEdit, QComboBox { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QLabel#statusLive { color: #22C55E; font-weight: 700; }
QLabel#statusWarn { color: #FFD60A; font-weight: 700; }
QLabel#statusErr { color: #FF3D57; font-weight: 700; }
QPushButton#goLive { background: #FF3D57; border: none; border-radius: 16px; padding: 16px; font-family: "Sora"; font-weight: 700; font-size: 18px; }
QPushButton#goLive[live="true"] { background: #0D1846; border: 2px solid #FF3D57; }
QPushButton#recBig { background: #0D1846; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 12px; font-weight: 700; }
QPushButton#recBig[on="true"] { border: 2px solid #FF3D57; color: #FF3D57; }
QPushButton#remove { background: transparent; border: none; color: rgba(255,255,255,0.45); }
QPushButton#remove:hover { color: #FF3D57; }
QScrollArea { background: transparent; border: none; }
QLabel#error { color: #FF3D57; }
)");
	resize(1180, 680);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(lbl(T("<b>Diffusion</b> et enregistrement"), "h1"));
	head->addStretch();
	head->addWidget(lbl(T("Toutes les plateformes en même temps · sans limite de durée"), "muted"));
	root->addLayout(head);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);

	// Left: destinations.
	auto *left = new QVBoxLayout;
	left->setSpacing(10);
	auto *lh = new QHBoxLayout;
	lh->addWidget(lbl(T("DESTINATIONS"), "eyebrow"));
	lh->addStretch();
	auto *add = new QPushButton(T("+ Ajouter une plateforme"));
	add->setObjectName("pill");
	add->setCursor(Qt::PointingHandCursor);
	connect(add, &QPushButton::clicked, this, [this, add] {
		QMenu menu(this);
		for (const PlatformPreset &p : Broadcaster::presets())
			menu.addAction(p.label, this, [this, id = p.id] { m_b->addDestination(id); });
		menu.exec(add->mapToGlobal(QPoint(0, add->height())));
	});
	lh->addWidget(add);
	left->addLayout(lh);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *host = new QWidget;
	host->setObjectName("rowsHost");
	host->setStyleSheet("QWidget#rowsHost { background: transparent; }");
	m_rows = new QVBoxLayout(host);
	m_rows->setContentsMargins(0, 0, 0, 0);
	m_rows->setSpacing(10);
	scroll->setWidget(host);
	left->addWidget(scroll, 1);
	cols->addLayout(left, 1);

	// Right: quality, recording, go live.
	auto *right = new QFrame;
	right->setObjectName("panel");
	right->setFixedWidth(340);
	auto *rv = new QVBoxLayout(right);
	rv->setContentsMargins(18, 16, 18, 16);
	rv->setSpacing(10);
	rv->addWidget(lbl(T("QUALITÉ DU DIRECT"), "eyebrow"));
	auto *quality = new QComboBox;
	const QVector<QPair<QString, int>> q = {{T("Économe · 3 Mb/s (4G)"), 3000},
						 {T("Standard · 6 Mb/s"), 6000},
						 {T("Haute · 9 Mb/s (fibre)"), 9000},
						 {T("Très haute · 15 Mb/s"), 15000},
						 {T("4K · 25 Mb/s"), 25000},
						 {T("4K · 35 Mb/s (fibre)"), 35000}};
	for (const auto &e : q)
		quality->addItem(e.first, e.second);
	for (int i = 0; i < q.size(); ++i)
		if (q[i].second == m_b->videoKbps())
			quality->setCurrentIndex(i);
	connect(quality, &QComboBox::currentIndexChanged, this,
		[this, quality](int) { m_b->setVideoKbps(quality->currentData().toInt()); });
	rv->addWidget(quality);
	auto *adapt = lbl(T("Le débit baisse tout seul si le réseau faiblit, puis remonte."), "muted");
	adapt->setWordWrap(true);
	rv->addWidget(adapt);
	rv->addWidget(lbl(T("Encodeur : ") + m_b->encoderLabel(), "muted"));
	connect(m_b, &Broadcaster::stateChanged, quality, [this, quality] {
		const int i = quality->findData(m_b->videoKbps());
		if (i >= 0 && i != quality->currentIndex()) {
			QSignalBlocker block(quality);
			quality->setCurrentIndex(i);
		}
	});

	// Delay between the régie and what the viewers see.
	rv->addSpacing(6);
	rv->addWidget(lbl(T("RETARD AVEC LES SPECTATEURS"), "eyebrow"));
	auto *fast = new QCheckBox(T("Retard le plus court"));
	fast->setChecked(Broadcaster::fastLive());
	fast->setToolTip(T("Une image clé par seconde, aucune image retenue par l'encodeur, envoi immédiat et son "
			   "attendu 300 ms au plus. L'image est un peu moins fine à débit égal. Le réglage du son "
			   "compte au prochain lancement."));
	rv->addWidget(fast);
	auto *delayInfo = lbl("", "muted");
	delayInfo->setWordWrap(true);
	delayInfo->setTextFormat(Qt::RichText);
	auto showDelay = [delayInfo](bool on) {
		delayInfo->setText(
			(on ? T("La régie ajoute environ une demi-seconde. ")
			    : T("La régie ajoute jusqu'à 2 secondes. ")) +
			T("Le reste vient de la plateforme. YouTube : choisir <b>Latence ultra-faible</b> dans "
			  "YouTube Studio (2 à 5 s). Twitch : 2 à 5 s. Facebook, Instagram, TikTok : 5 à 15 s, "
			  "sans réglage."));
	};
	showDelay(fast->isChecked());
	connect(fast, &QCheckBox::toggled, this, [this, showDelay](bool on) {
		m_b->setFastLive(on);
		showDelay(on);
	});
	connect(m_b, &Broadcaster::stateChanged, fast, [this, fast] { fast->setEnabled(!m_b->streaming()); });
	fast->setEnabled(!m_b->streaming());
	rv->addWidget(delayInfo);

	// Network test: how fast this computer sends, and what each platform can get.
	rv->addSpacing(6);
	rv->addWidget(lbl(T("CONNEXION"), "eyebrow"));
	m_testInfo = lbl(T("Testez la connexion avant le direct : chaque plateforme est un envoi en plus."), "muted");
	m_testInfo->setWordWrap(true);
	rv->addWidget(m_testInfo);
	auto *testRow = new QHBoxLayout;
	m_testBtn = new QPushButton(T("Tester ma connexion"));
	m_testBtn->setObjectName("pill");
	m_applyBtn = new QPushButton(T("Appliquer le conseil"));
	m_applyBtn->setObjectName("pill");
	m_applyBtn->setVisible(false);
	testRow->addWidget(m_testBtn);
	testRow->addWidget(m_applyBtn);
	testRow->addStretch();
	rv->addLayout(testRow);
	m_test = new NetTest(this);
	connect(m_testBtn, &QPushButton::clicked, this, [this] {
		m_testBtn->setEnabled(false);
		m_applyBtn->setVisible(false);
		m_testInfo->setText(T("Test en cours… (10 secondes)"));
		m_test->start();
	});
	connect(m_test, &NetTest::progress, this,
		[this](int p) { m_testInfo->setText(QString(T("Test en cours… %1 %")).arg(p)); });
	connect(m_test, &NetTest::finished, this, [this](double up, const QString &err) {
		m_testBtn->setEnabled(true);
		m_testBtn->setText(T("Refaire le test"));
		if (up <= 0) {
			m_testInfo->setText(T("Test impossible : ") + err);
			return;
		}
		m_plan = m_b->recommend(up);
		QString text = QString(T("Envoi mesuré : %1. Conseil : qualité %2 pour %3 envoyés.")).arg(mbps(up), mbps(m_plan.kbps), mbps(m_plan.totalKbps));
		if (!m_plan.fits)
			text += " " + T("La connexion est trop juste pour toutes ces plateformes : coupez-en une ou passez en filaire.");
		m_testInfo->setText(text);
		m_applyBtn->setVisible(true);
		rebuild();
	});
	connect(m_applyBtn, &QPushButton::clicked, this, [this] {
		m_b->applyPlan(m_plan);
		m_applyBtn->setVisible(false);
	});

	rv->addSpacing(10);
	rv->addWidget(lbl(T("ENREGISTREMENT"), "eyebrow"));
	m_recInfo = lbl("", "muted");
	m_recInfo->setWordWrap(true);
	rv->addWidget(m_recInfo);
	auto *folder = new QPushButton(T("Choisir le dossier…"));
	folder->setObjectName("pill");
	connect(folder, &QPushButton::clicked, this, [this] {
		const QString d = QFileDialog::getExistingDirectory(this, T("Dossier des enregistrements"), m_b->recordFolder());
		if (!d.isEmpty()) {
			m_b->setRecordFolder(d);
			refreshLive();
		}
	});
	rv->addWidget(folder, 0, Qt::AlignLeft);
	m_rec = new QPushButton;
	m_rec->setObjectName("recBig");
	m_rec->setCursor(Qt::PointingHandCursor);
	connect(m_rec, &QPushButton::clicked, this, [this] {
		QString err;
		if (m_b->recording())
			m_b->stopRecording();
		else if (!m_b->startRecording(&err))
			m_error->setText(err);
	});
	rv->addWidget(m_rec);
	auto *recV = new QCheckBox(T("Enregistrer aussi en vertical 9:16"));
	recV->setChecked(m_b->recordVertical());
	connect(recV, &QCheckBox::toggled, this, [this](bool c) { m_b->setRecordVertical(c); });
	connect(m_b, &Broadcaster::stateChanged, recV, [this, recV] {
		recV->setEnabled(!m_b->recording());
		recV->setChecked(m_b->recordVertical());
	});
	rv->addWidget(recV);
	// Each camera in its own file too, for the editing studio (multicam).
	auto *recIso = new QCheckBox(T("Enregistrer aussi chaque caméra séparément (montage multicam)"));
	recIso->setToolTip(T("Un fichier par caméra, plus le journal des plans passés à l'antenne : le studio de montage refait le direct et vous pouvez changer d'angle après."));
	recIso->setChecked(appsettings::get("montage/iso", true).toBool());
	connect(recIso, &QCheckBox::toggled, this, [](bool c) { appsettings::set("montage/iso", c); });
	connect(m_b, &Broadcaster::stateChanged, recIso, [this, recIso] { recIso->setEnabled(!m_b->recording()); });
	rv->addWidget(recIso);

	rv->addStretch();
	m_summary = lbl("", "muted");
	m_summary->setWordWrap(true);
	rv->addWidget(m_summary);
	m_error = lbl("", "error");
	m_error->setWordWrap(true);
	rv->addWidget(m_error);
	m_go = new QPushButton;
	m_go->setObjectName("goLive");
	m_go->setCursor(Qt::PointingHandCursor);
	connect(m_go, &QPushButton::clicked, this, [this] {
		m_error->clear();
		QString err;
		if (m_b->streaming())
			m_b->stopStreaming();
		else if (!m_b->startStreaming(&err))
			m_error->setText(err);
	});
	rv->addWidget(m_go);
	cols->addWidget(right);
	root->addLayout(cols, 1);

	connect(m_b, &Broadcaster::stateChanged, this, [this] {
		if (!m_editing)
			rebuild();
	});
	connect(m_b, &Broadcaster::statsChanged, this, &DiffusionDialog::refreshLive);
	auto *clock = new QTimer(this);
	connect(clock, &QTimer::timeout, this, &DiffusionDialog::refreshLive);
	clock->start(1000);
	rebuild();
}

void DiffusionDialog::rebuild()
{
	while (QLayoutItem *it = m_rows->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	m_statusLabels.clear();
	if (m_plan.maxHeight.size() != m_b->destinations().size())
		m_plan = LivePlan(); // a platform was added or removed: test again
	for (int i = 0; i < m_b->destinations().size(); ++i)
		m_rows->addWidget(makeRow(i));
	if (m_b->destinations().isEmpty()) {
		auto *empty = lbl(T("Aucune destination. Ajoutez YouTube, Facebook, Instagram, TikTok, Twitch, LinkedIn ou un autre serveur."),
				  "muted");
		empty->setWordWrap(true);
		m_rows->addWidget(empty);
	}
	m_rows->addStretch();
	refreshLive();
}

QWidget *DiffusionDialog::makeRow(int i)
{
	Destination &d = m_b->destinations()[i];
	auto *f = new QFrame;
	f->setObjectName("dest");
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(14, 12, 14, 12);
	v->setSpacing(8);

	auto *top = new QHBoxLayout;
	auto *badge = lbl(d.name, "badge");
	badge->setStyleSheet(badgeStyle(d.platform));
	top->addWidget(badge);
	auto *status = new QLabel;
	m_statusLabels << status;
	top->addWidget(status, 1);
	auto *on = new QCheckBox(m_b->streaming() ? T("À l'antenne") : T("Active"));
	on->setChecked(d.enabled);
	on->setToolTip(T("Pendant le direct : cochez pour rejoindre, décochez pour couper cette plateforme. Les autres continuent."));
	connect(on, &QCheckBox::toggled, this, [this, i](bool v) {
		// Later: the row is rebuilt when the platform's state changes.
		QTimer::singleShot(0, this, [this, i, v] {
			QString err;
			if (!m_b->setDestinationLive(i, v, &err) && !err.isEmpty())
				m_error->setText(m_b->destinations()[i].name + " : " + (err.startsWith("Erreur : ") ? T("Erreur : ") + T(err.mid(9)) : T(err)));
			refreshLive();
		});
	});
	top->addWidget(on);
	auto *rm = new QPushButton(T("Retirer"));
	rm->setObjectName("remove");
	// During the live a platform is cut first, then it can be removed.
	const bool locked = m_b->streaming() && d.enabled;
	rm->setEnabled(!locked);
	connect(rm, &QPushButton::clicked, this, [this, i] {
		QTimer::singleShot(0, this, [this, i] { m_b->removeDestination(i); });
	});
	top->addWidget(rm);
	v->addLayout(top);

	auto *fields = new QHBoxLayout;
	auto *server = new QLineEdit(d.server);
	server->setPlaceholderText(T("Adresse du serveur (rtmps://…, srt://…, https://… WHIP)"));
	auto *key = new QLineEdit(d.key);
	key->setPlaceholderText(d.protocol() == "rtmp" ? T("Clé de diffusion") : T("Clé ou jeton (facultatif)"));
	key->setEchoMode(QLineEdit::Password);
	for (QLineEdit *e : {server, key})
		e->setEnabled(!locked);
	connect(server, &QLineEdit::textEdited, this, [this, i](const QString &t) { m_b->destinations()[i].server = t.trimmed(); });
	connect(key, &QLineEdit::textEdited, this, [this, i](const QString &t) { m_b->destinations()[i].key = t.trimmed(); });
	fields->addWidget(server, 3);
	fields->addWidget(key, 2);
	auto *format = new QComboBox;
	format->addItem(T("Horizontal 16:9"), "16:9");
	format->addItem(T("Vertical 9:16"), "9:16");
	format->addItem(T("Carré 1:1"), "1:1");
	format->addItem(T("Portrait 4:5"), "4:5");
	format->addItem(T("Classique 4:3"), "4:3");
	format->setCurrentIndex(qMax(0, format->findData(d.format)));
	format->setToolTip(T("Carré 1:1 et portrait 4:5 : fil Instagram, Facebook et LinkedIn. Même cadrage que le vertical."));
	format->setEnabled(!locked);
	connect(format, &QComboBox::currentIndexChanged, this,
		[this, i, format](int) { m_b->destinations()[i].format = format->currentData().toString(); });
	fields->addWidget(format, 1);
	auto *size = new QComboBox;
	size->addItem(T("Qualité du programme"), 0);
	size->addItem(T("Full HD 1080p max"), 1080);
	size->addItem(T("HD 720p max"), 720);
	size->setCurrentIndex(qMax(0, size->findData(d.maxHeight)));
	size->setToolTip(T("Facebook, Instagram et TikTok s'arrêtent au 1080p : un direct 4K leur est envoyé en Full HD."));
	size->setEnabled(!locked);
	connect(size, &QComboBox::currentIndexChanged, this,
		[this, i, size](int) { m_b->destinations()[i].maxHeight = size->currentData().toInt(); });
	fields->addWidget(size, 1);
	v->addLayout(fields);
	if (i < m_plan.maxHeight.size() && (m_plan.maxHeight[i] >= 0 || d.enabled)) {
		const bool off = m_plan.maxHeight[i] < 0;
		auto *reco = lbl(off ? T("Conseillé : couper cette plateforme, la connexion est trop juste")
				     : QString(T("Conseillé : %1 · %2")).arg(pictureLabel(d, m_plan.maxHeight[i]), mbps(m_plan.destKbps[i])),
				 "muted");
		reco->setStyleSheet(off ? "font-size: 11px; color: #FFD60A;" : "font-size: 11px; color: #22C55E;");
		v->addWidget(reco);
	}
	for (const PlatformPreset &p : Broadcaster::presets())
		if (p.id == d.platform) {
			auto *help = lbl(T("Où trouver la clé : ") + p.help, "muted");
			help->setStyleSheet("font-size: 11px;");
			v->addWidget(help);
		}
	return f;
}

void DiffusionDialog::refreshLive()
{
	auto &list = m_b->destinations();
	int live = 0;
	double total = 0;
	for (int i = 0; i < list.size() && i < m_statusLabels.size(); ++i) {
		const Destination &d = list[i];
		QString text = d.status.startsWith("Erreur : ") ? T("Erreur : ") + T(d.status.mid(9)) : T(d.status);
		if (d.status == "En direct") {
			++live;
			total += d.kbps;
			text = QString(T("● En direct · %1 Mb/s")).arg(d.kbps / 1000.0, 0, 'f', 1);
			if (d.dropped > 0)
				text += QString(T(" · %1 images perdues")).arg(d.dropped);
		}
		QLabel *l = m_statusLabels[i];
		l->setText(text);
		l->setObjectName(d.status == "En direct"         ? "statusLive"
				 : d.status.startsWith("Erreur") ? "statusErr"
				 : d.status.startsWith("Reconnexion") || d.status.startsWith("Connexion") ? "statusWarn"
													   : "muted");
		l->style()->unpolish(l);
		l->style()->polish(l);
	}
	m_go->setText(m_b->streaming() ? T("Arrêter le direct  ·  ") + hms(m_b->streamMs()) : T("Passer en direct"));
	m_go->setProperty("live", m_b->streaming());
	m_go->style()->unpolish(m_go);
	m_go->style()->polish(m_go);
	m_summary->setText(m_b->streaming()
				   ? QString(T("%1 plateforme(s) en direct · %2 Mb/s envoyés")).arg(live).arg(total / 1000.0, 0, 'f', 1)
				   : QString(T("%1 destination(s) prête(s)")).arg(std::count_if(list.begin(), list.end(), [](const Destination &d) {
					     return d.ready();
				     })));
	m_rec->setText(m_b->recording() ? T("■  Arrêter l'enregistrement  ·  ") + hms(m_b->recordMs())
					: T("●  Enregistrer sur le disque"));
	m_rec->setProperty("on", m_b->recording());
	m_rec->style()->unpolish(m_rec);
	m_rec->style()->polish(m_rec);
	m_recInfo->setText(m_b->recording() ? T("Fichier : ") + m_b->lastRecording()
					    : T("Dossier : ") + m_b->recordFolder() + T("\nFichier MKV : lisible même après une coupure."));
}
