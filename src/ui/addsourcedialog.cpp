#include "addsourcedialog.h"
#include "core/audiomixer.h"
#include "core/camformat.h"
#include "core/camfinder.h"
#include "core/platform.h"
#include "core/usbhints.h"
#include <QPointer>
#include <QApplication>
#include <QPlainTextEdit>
#include "i18n.h"
#include "core/appsettings.h"
#include "core/guests.h"
#include "qr.h"
#include <QTcpServer>
#include <QUrl>
#include "core/studio.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QButtonGroup>
#include <QUdpSocket>
#include <QTimer>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

// Port the phones send to, chosen in the settings (9000 by default).
static int phonePort() { return appsettings::get("telephone/port", 9000).toInt(); }

// First RTMP port nobody listens on yet, so several software sources can coexist.
static int freeRtmpPort()
{
	for (int p = 1935; p < 1965; ++p) {
		QTcpServer probe;
		if (probe.listen(QHostAddress::Any, quint16(p)))
			return p;
	}
	return 1935;
}

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

AddSourceDialog::AddSourceDialog(Studio *studio, QWidget *parent) : QDialog(parent), m_studio(studio)
{
	setWindowTitle(T("Ajouter une source"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { background: #0D1846; border-radius: 12px; padding: 10px 12px; margin: 3px 0; }
QListWidget::item:selected { background: #1A5BFF; }
QListWidget::item:disabled { color: rgba(255,255,255,0.35); }
QLineEdit, QComboBox { background: #0D1846; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 12px; font-weight: 700; font-size: 14px; }
QPushButton#primary:disabled { background: rgba(26,91,255,0.35); color: rgba(255,255,255,0.5); }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#code { font-family: monospace; font-size: 16px; background: #0D1846; border-radius: 10px; padding: 10px; }
)");
	resize(1180, 640);
	m_categories = catalog::categories();

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *title = new QLabel(T("Ajouter une <b>source</b>"));
	title->setObjectName("h1");
	root->addWidget(title);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);

	// Left: kinds of sources.
	m_kinds = new QListWidget;
	m_kinds->setFixedWidth(270);
	m_kinds->setWordWrap(true);
	m_kinds->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	for (const SourceCategory &c : m_categories) {
		auto *it = new QListWidgetItem(c.label + "\n" + c.description);
		if (c.kind == SourceCategory::Unavailable)
			it->setToolTip(c.missing);
		m_kinds->addItem(it);
	}
	cols->addWidget(m_kinds);

	// Middle: devices / file / phone address, depending on the kind.
	auto *midPanel = new QFrame;
	midPanel->setObjectName("panel");
	auto *mid = new QVBoxLayout(midPanel);
	mid->setContentsMargins(16, 14, 16, 14);
	m_devicesTitle = lbl("", "eyebrow");
	mid->addWidget(m_devicesTitle);
	m_middle = new QStackedWidget;

	auto *devPage = new QWidget;
	auto *dv = new QVBoxLayout(devPage);
	dv->setContentsMargins(0, 0, 0, 0);
	m_devices = new QListWidget;
	dv->addWidget(m_devices, 1);
	m_devHelp = lbl("", "muted");
	m_devHelp->setWordWrap(true);
	m_devHelp->setTextFormat(Qt::RichText);
	m_devHelp->hide();
	dv->addWidget(m_devHelp);
	auto *devButtons = new QHBoxLayout;
	auto *refresh = new QPushButton(T("Rechercher à nouveau"));
	refresh->setObjectName("pill");
	devButtons->addWidget(refresh);
	m_camSettings = new QPushButton(T("Autoriser la caméra…"));
	m_camSettings->setObjectName("pill");
	m_camSettings->hide();
	devButtons->addWidget(m_camSettings);
	devButtons->addStretch();
	dv->addLayout(devButtons);
	// Forget the old answer first (an update makes macOS refuse silently), ask
	// again, and open the system page only if it is still refused.
	connect(m_camSettings, &QPushButton::clicked, this, [this] {
		platform::resetCameraAccess();
		if (platform::cameraAccess() != platform::CameraAccess::NotAsked) {
			platform::openCameraSettings();
			return;
		}
		QPointer<AddSourceDialog> self(this);
		platform::requestCameraAccess([self](bool granted) {
			if (!granted)
				platform::openCameraSettings();
			if (self) {
				self->m_devSignature.clear();
				self->refreshDevices();
			}
		});
	});
	auto *diag = m_camDiag = new QPushButton(T("Diagnostic caméras"));
	diag->setObjectName("pill");
	devButtons->insertWidget(devButtons->count() - 1, diag);
	connect(diag, &QPushButton::clicked, this, [this] { showCameraReport(); });
	// A camera plugged (or an iPhone unlocked) while the window is open shows by itself.
	m_devTimer = new QTimer(this);
	m_devTimer->setInterval(3000);
	connect(m_devTimer, &QTimer::timeout, this, [this] {
		if (isVisible() && m_middle->currentIndex() == 0)
			refreshDevices();
	});
	m_middle->addWidget(devPage);

	auto *filePage = new QWidget;
	auto *fv = new QVBoxLayout(filePage);
	fv->setContentsMargins(0, 0, 0, 0);
	m_fileHelp = lbl("", "muted");
	m_fileHelp->setWordWrap(true);
	fv->addWidget(m_fileHelp);
	m_pick = new QPushButton;
	m_pick->setObjectName("pill");
	fv->addWidget(m_pick, 0, Qt::AlignLeft);
	fv->addStretch();
	m_middle->addWidget(filePage);

	auto *phonePage = new QWidget;
	auto *pv = new QVBoxLayout(phonePage);
	pv->setContentsMargins(0, 0, 0, 0);
	m_netHelp = lbl("", "muted");
	m_netHelp->setWordWrap(true);
	pv->addWidget(m_netHelp);
	m_phoneUrl = lbl("", "code");
	m_phoneUrl->setTextInteractionFlags(Qt::TextSelectableByMouse);
	pv->addWidget(m_phoneUrl);
	m_netKey = lbl("", "code");
	m_netKey->setTextInteractionFlags(Qt::TextSelectableByMouse);
	pv->addWidget(m_netKey);
	// OBS / vMix: which protocol, which software, the steps, copy buttons, signal.
	m_obsBox = new QWidget;
	auto *ov = new QVBoxLayout(m_obsBox);
	ov->setContentsMargins(0, 4, 0, 0);
	ov->setSpacing(8);
	const auto pills = [&](QButtonGroup *&group, const QStringList &labels) {
		group = new QButtonGroup(this);
		auto *row = new QHBoxLayout;
		row->setSpacing(6);
		for (int i = 0; i < labels.size(); ++i) {
			auto *b = new QPushButton(labels[i]);
			b->setObjectName("pill");
			b->setCheckable(true);
			b->setStyleSheet("QPushButton:checked { background: #1A5BFF; }");
			group->addButton(b, i);
			row->addWidget(b);
		}
		group->button(0)->setChecked(true);
		row->addStretch();
		ov->addLayout(row);
	};
	pills(m_obsApp, {QStringLiteral("OBS Studio"), QStringLiteral("vMix")});
	pills(m_obsProto, {T("RTMP · le plus simple"), T("SRT · plus stable en Wi-Fi")});
	m_obsSteps = lbl("", "muted");
	m_obsSteps->setTextFormat(Qt::RichText);
	ov->addWidget(m_obsSteps);
	auto *copyRow = new QHBoxLayout;
	auto *copyAddr = new QPushButton(T("Copier l'adresse"));
	copyAddr->setObjectName("pill");
	auto *copyKey = new QPushButton(T("Copier la clé"));
	copyKey->setObjectName("pill");
	copyRow->addWidget(copyAddr);
	copyRow->addWidget(copyKey);
	copyRow->addStretch();
	ov->addLayout(copyRow);
	m_obsSignal = lbl("", "muted");
	ov->addWidget(m_obsSignal);
	pv->addWidget(m_obsBox);
	connect(copyAddr, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(m_obsAddress); });
	connect(copyKey, &QPushButton::clicked, this, [this, copyKey] {
		QGuiApplication::clipboard()->setText(m_obsKey);
		Q_UNUSED(copyKey);
	});
	connect(m_obsApp, &QButtonGroup::idClicked, this, [this] { refreshObs(); });
	connect(m_obsProto, &QButtonGroup::idClicked, this, [this] { refreshObs(); });
	auto *signalTimer = new QTimer(this);
	connect(signalTimer, &QTimer::timeout, this, [this] {
		if (!m_obsBox->isVisible())
			return;
		const uint32_t w = m_candidate ? obs_source_get_width(m_candidate) : 0;
		const uint32_t h = m_candidate ? obs_source_get_height(m_candidate) : 0;
		m_obsSignal->setText(w && h ? QString(T("<span style='color:#22C55E'>●</span> Image reçue : %1 × %2. "
							"Vous pouvez l'ajouter."))
						      .arg(w)
						      .arg(h)
					    : T("<span style='color:#FFB020'>●</span> En attente : lancez la diffusion dans le "
						"logiciel."));
	});
	signalTimer->start(700);
	pv->addWidget(lbl(T("L'image apparaît dans l'aperçu dès que l'appareil envoie."), "muted"));
	pv->addStretch();
	m_middle->addWidget(phonePage);

	auto *naPage = new QWidget;
	auto *nv = new QVBoxLayout(naPage);
	nv->setContentsMargins(0, 0, 0, 0);
	m_info = lbl("", "muted");
	nv->addWidget(m_info);
	nv->addStretch();
	m_middle->addWidget(naPage);

	auto *guestPage = new QWidget;
	auto *gv = new QVBoxLayout(guestPage);
	gv->setContentsMargins(0, 0, 0, 0);
	m_guestHelp = lbl("", "muted");
	m_guestHelp->setWordWrap(true);
	gv->addWidget(m_guestHelp);
	auto *gq = new QHBoxLayout;
	m_guestQr = new QLabel;
	m_guestQr->setFixedSize(180, 180);
	gq->addWidget(m_guestQr, 0, Qt::AlignTop);
	auto *gr = new QVBoxLayout;
	m_guestLink = lbl("", "code");
	m_guestLink->setWordWrap(true);
	m_guestLink->setTextInteractionFlags(Qt::TextSelectableByMouse);
	gr->addWidget(m_guestLink);
	auto *copy = new QPushButton(T("Copier le lien"));
	copy->setObjectName("pill");
	connect(copy, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(m_guestLink->text()); });
	gr->addWidget(copy, 0, Qt::AlignLeft);
	m_guestVoice = lbl("", "muted");
	m_guestVoice->setWordWrap(true);
	gr->addWidget(m_guestVoice);
	gr->addStretch();
	gq->addLayout(gr, 1);
	gv->addLayout(gq);
	gv->addStretch();
	m_middle->addWidget(guestPage);

	auto *linkPage = new QWidget;
	auto *lv = new QVBoxLayout(linkPage);
	lv->setContentsMargins(0, 0, 0, 0);
	m_linkHelp = lbl("", "muted");
	m_linkHelp->setWordWrap(true);
	lv->addWidget(m_linkHelp);
	m_link = new QLineEdit;
	lv->addWidget(m_link);
	auto *connectLink = new QPushButton(T("Connecter"));
	connectLink->setObjectName("pill");
	auto *linkButtons = new QHBoxLayout;
	linkButtons->addWidget(connectLink);
	// IP cameras: find them on the network, the address is written for you.
	auto *find = m_findCams = new QPushButton(T("Trouver les caméras du réseau"));
	find->setObjectName("pill");
	linkButtons->addWidget(find);
	linkButtons->addStretch();
	lv->addLayout(linkButtons);
	lv->addStretch();
	m_middle->addWidget(linkPage);
	auto *finder = new CamFinder(this);
	connect(find, &QPushButton::clicked, this, [find, finder] {
		find->setEnabled(false);
		find->setText(T("Recherche…"));
		finder->search();
	});
	connect(finder, &CamFinder::finished, this, [this, find, finder] {
		find->setEnabled(true);
		find->setText(T("Trouver les caméras du réseau"));
		if (finder->found().isEmpty()) {
			m_linkHelp->setText(T("Aucune caméra n'a répondu. Vérifiez qu'elle est sur le même réseau que l'ordinateur, ou tapez son adresse."));
			return;
		}
		QMenu menu(this);
		for (const FoundCamera &c : finder->found())
			menu.addAction(QString("%1 · %2").arg(c.name, c.ip), this, [this, c] {
				// The usual RTSP address; the login and the path are in the camera's notice.
				m_link->setText("rtsp://" + c.ip + ":554/");
				m_linkHelp->setText(T("Complétez l'adresse avec l'identifiant et le chemin du flux de la caméra, "
						      "ex. rtsp://admin:motdepasse@") + c.ip + ":554/stream1");
				m_link->setFocus();
			});
		menu.exec(find->mapToGlobal(QPoint(0, find->height())));
	});

	auto openLink = [this] {
		QString url = m_link->text().trimmed();
		if (url.isEmpty())
			return;
		if (!url.contains("://"))
			url = (m_categories[m_category].key == "ipcam" ? "rtsp://" : "https://") + url;
		m_candidateValue.clear(); // same address again = reconnect
		selectDevice(url, QUrl(url).host().isEmpty() ? m_categories[m_category].label : QUrl(url).host());
	};
	connect(connectLink, &QPushButton::clicked, this, openLink);
	connect(m_link, &QLineEdit::returnPressed, this, openLink);
	mid->addWidget(m_middle, 1);
	cols->addWidget(midPanel, 1);

	// Right: live preview and placement.
	auto *right = new QFrame;
	right->setObjectName("panel");
	right->setFixedWidth(340);
	auto *rv = new QVBoxLayout(right);
	rv->setContentsMargins(14, 14, 14, 14);
	rv->setSpacing(10);
	rv->addWidget(lbl(T("APERÇU"), "eyebrow"));
	auto *pf = new QFrame;
	pf->setObjectName("previewFrame");
	auto *pfl = new QVBoxLayout(pf);
	pfl->setContentsMargins(6, 6, 6, 6);
	m_preview = new SourceDisplay;
	m_preview->setFixedHeight(170);
	pfl->addWidget(m_preview);
	rv->addWidget(pf);
	rv->addWidget(lbl(T("Nom dans la régie"), "muted"));
	m_name = new QLineEdit;
	rv->addWidget(m_name);
	// An imported source goes to the source library; it becomes part of a
	// scene only when asked (here, or later in the scene editor).
	m_makeScene = new QCheckBox(T("Créer aussi une scène avec cette source"));
	m_makeScene->setChecked(false);
	rv->addWidget(m_makeScene);
	// A camera can bring its sound too (its own microphone, or the sound of
	// an HDMI cable). Off at first: the studio microphones usually make the
	// sound, and a second one would echo. One click turns it on, here or
	// later beside the camera in the scene's sources.
	m_camSound = new QCheckBox(T("Prendre aussi le son de la caméra"));
	m_camSound->setChecked(false);
	m_camSound->setToolTip(T("Le micro de la caméra (ou le son du câble HDMI) arrive dans la console. "
				 "Vous pourrez l'allumer ou l'éteindre à tout moment à côté de la caméra."));
	m_camSound->hide();
	rv->addWidget(m_camSound);
	auto *groupLabel = lbl(T("Onglet de la scène"), "muted");
	rv->addWidget(groupLabel);
	m_group = new QComboBox;
	m_group->setEditable(true);
	m_group->addItems(QStringList{T("Plans")} + studio->groups());
	rv->addWidget(m_group);
	groupLabel->setVisible(false);
	m_group->setVisible(false);
	connect(m_makeScene, &QCheckBox::toggled, this, [groupLabel, this](bool on) {
		groupLabel->setVisible(on);
		m_group->setVisible(on);
	});
	auto *libHelp = lbl(T("La source va dans la bibliothèque « Sources ». Ouvrez ensuite une scène (touche Q) "
			      "pour la placer où vous voulez, avec d'autres sources."), "muted");
	libHelp->setWordWrap(true);
	rv->addWidget(libHelp);
	rv->addStretch();
	m_add = new QPushButton(T("Ajouter aux sources"));
	m_add->setObjectName("primary");
	m_add->setEnabled(false);
	rv->addWidget(m_add);
	cols->addWidget(right);
	root->addLayout(cols, 1);

	connect(m_kinds, &QListWidget::currentRowChanged, this, &AddSourceDialog::selectCategory);
	connect(refresh, &QPushButton::clicked, this, [this] {
		m_devSignature.clear(); // rebuild even if nothing changed
		refreshDevices();
	});
	connect(m_devices, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
		if (it)
			selectDevice(it->data(Qt::UserRole).toString(), it->text());
	});
	connect(m_pick, &QPushButton::clicked, this, [this] {
		if (m_categories[m_category].key == "slides") {
			const QString dir = QFileDialog::getExistingDirectory(this, T("Choisir le dossier des images"));
			if (dir.isEmpty())
				return;
			if (catalog::imagesIn(dir).isEmpty()) {
				m_fileHelp->setText(T("Ce dossier ne contient pas d'images (PNG, JPG). Exportez la présentation en images, puis choisissez le dossier."));
				return;
			}
			selectDevice(dir, QFileInfo(dir).fileName());
			return;
		}
		const QString f = QFileDialog::getOpenFileName(
			this, T("Choisir un média"), QString(),
			T("Médias (*.mp4 *.mov *.mkv *.webm *.m4v *.mp3 *.wav *.m4a *.png *.jpg *.jpeg);;Tous (*)"));
		if (!f.isEmpty())
			selectDevice(f, QFileInfo(f).completeBaseName());
	});
	connect(m_add, &QPushButton::clicked, this, &AddSourceDialog::addToRegie);
	m_kinds->setCurrentRow(0);
}

AddSourceDialog::~AddSourceDialog()
{
	clearCandidate();
}

void AddSourceDialog::clearCandidate()
{
	m_preview->setSource(nullptr);
	if (m_candidate) {
		obs_source_dec_active(m_candidate);
		obs_source_remove(m_candidate);
		obs_source_release(m_candidate);
		m_candidate = nullptr;
	}
	m_candidateValue.clear();
	m_add->setEnabled(false);
}

void AddSourceDialog::selectCategory(int row)
{
	if (row < 0 || row >= m_categories.size())
		return;
	clearCandidate();
	m_category = row;
	const SourceCategory &c = m_categories[row];
	m_name->clear();
	m_devSignature.clear();
	m_devHelp->hide();
	m_camSettings->hide();
	m_camSound->setVisible(c.key == "camera" || c.key == "decklink" || c.key == "ndi" || c.key == "ipcam" || c.key == "phone");
	if (c.kind == SourceCategory::Devices && (c.key == "camera" || c.key == "decklink"))
		m_devTimer->start();
	else
		m_devTimer->stop();
	switch (c.kind) {
	case SourceCategory::Devices:
		m_devicesTitle->setText(c.key == "ndi"	    ? T("CAMÉRAS NDI TROUVÉES SUR LE RÉSEAU")
					: c.key == "screen" ? T("ÉCRANS DE CET ORDINATEUR")
					: c.key == "window" ? T("FENÊTRES OUVERTES")
					: c.key == "decklink" ? T("ENTRÉES BLACKMAGIC")
							    : T("CAMÉRAS BRANCHÉES"));
		m_middle->setCurrentIndex(0);
		refreshDevices();
		break;
	case SourceCategory::File:
		if (c.key == "slides") {
			m_devicesTitle->setText(T("DOSSIER D'IMAGES"));
			m_fileHelp->setText(T("Choisissez un dossier de photos : elles défilent toutes les 6 secondes, en fondu. "
					      "Pour une présentation PowerPoint ou Keynote, exportez-la en images (Fichier › Exporter › PNG), "
					      "ou ajoutez sa fenêtre avec « Fenêtre d'un logiciel »."));
			m_pick->setText(T("Choisir un dossier…"));
		} else {
			m_devicesTitle->setText(T("FICHIER"));
			m_fileHelp->setText(T("Choisissez une vidéo, une photo ou un fichier son. Il passera en boucle."));
			m_pick->setText(T("Choisir un fichier…"));
		}
		m_middle->setCurrentIndex(1);
		break;
	case SourceCategory::Network:
		m_devicesTitle->setText(T("ADRESSE À ENTRER DANS L'ENCODEUR"));
		m_middle->setCurrentIndex(2);
		m_obsBox->setVisible(c.key == "obs");
		if (c.key == "obs") {
			refreshObs();
		} else if (c.key == "software") {
			const int port = freeRtmpPort();
			m_netHelp->setText(T("Dans OBS, vMix, Zoom (diffusion personnalisée) ou une appli mobile, choisissez "
					     "« Serveur personnalisé » et entrez cette adresse et cette clé. Sur un autre ordinateur, "
					     "il doit être sur le même réseau."));
			m_phoneUrl->setText(catalog::localUrl("rtmp", port, "/live"));
			m_netKey->setText(T("Clé : ") + "studiospace");
			m_netKey->show();
			selectDevice(QString::number(port), T("Autre logiciel"));
		} else {
			m_netHelp->setText(T("Dans l'appli Larix Broadcaster (gratuite), un boîtier ou un logiciel qui envoie en SRT, "
					     "entrez cette adresse. L'appareil et la régie doivent être sur le même réseau."));
			m_phoneUrl->setText(catalog::phoneUrl(phonePort()));
			m_netKey->hide();
			selectDevice(QString::number(phonePort()), T("Encodeur SRT"));
		}
		break;
	case SourceCategory::Link:
		m_link->clear();
		m_findCams->setVisible(c.key == "ipcam");
		if (c.key == "ipcam") {
			m_devicesTitle->setText(T("ADRESSE RTSP DE LA CAMÉRA"));
			m_linkHelp->setText(T("Elle est dans la notice ou l'appli de la caméra. Exemple : "
					      "rtsp://admin:motdepasse@192.168.1.20:554/stream1"));
			m_link->setPlaceholderText("rtsp://…");
		} else if (c.key == "web") {
			m_devicesTitle->setText(T("ADRESSE DE LA PAGE"));
			m_linkHelp->setText(T("Collez l'adresse d'une page : scores, chat du direct, alertes, minuteur…"));
			m_link->setPlaceholderText("https://…");
		} else {
			m_devicesTitle->setText(T("ADRESSE DE LA VIDÉO"));
			m_linkHelp->setText(T("Collez le lien direct d'une vidéo (.mp4) ou d'un direct (.m3u8, rtmp://, srt://). "
					      "Les liens de page YouTube ou Facebook ne sont pas des vidéos directes."));
			m_link->setPlaceholderText("https://…/video.mp4");
		}
		m_middle->setCurrentIndex(5);
		m_link->setFocus();
		break;
	case SourceCategory::Guest: {
		const bool cam = c.key == "phone", mic = c.key == "micphone";
		m_devicesTitle->setText(cam || mic ? T("SCANNEZ AVEC LE TÉLÉPHONE") : T("LIEN POUR L'INVITÉ"));
		const QString room = guests::newRoom();
		const QString link = GuestHub::instance()
					     ? GuestHub::instance()->linkForMode(room, cam ? "camera" : mic ? "micro" : "")
					     : room;
		m_guestLink->setText(link);
		m_guestQr->setPixmap(QPixmap::fromImage(qrImage(link, 180)));
		m_guestHelp->setText(cam ? T("Sur le téléphone, ouvrez l'appareil photo et visez ce code. La page s'ouvre : "
					     "choisissez 720p, 1080p ou 4K et touchez « Connecter la caméra ». Rien à installer.")
					 : T("Envoyez ce lien à l'invité (WhatsApp, e-mail…). Il l'ouvre sur son téléphone ou son "
					     "ordinateur, autorise la caméra et le micro, et apparaît ici. Rien à installer."));
		m_guestVoice->setText(cam ? T("Marche sur le même Wi-Fi, un autre Wi-Fi ou en 4G : il suffit d'Internet des deux "
					      "côtés. Branchez le téléphone et posez-le sur un pied.")
					  : T("Sa voix arrive dans la console, toujours dans le mix. Il entend le studio, sans écho."));
		if (mic) {
			m_guestHelp->setText(T("Sur le téléphone de la personne, ouvrez l'appareil photo et visez ce code. La page "
					       "s'ouvre : écrivez son nom et touchez « Connecter le micro ». Rien à installer."));
			m_guestVoice->setText(T("Le téléphone devient un micro-cravate : une tranche dans la console, rien à "
						"l'image. Même Wi-Fi, autre Wi-Fi ou 4G. Gardez-le branché, à 20 cm de la bouche."));
		}
		m_middle->setCurrentIndex(4);
		selectDevice(room, cam ? T("Téléphone") : mic ? T("Micro téléphone") : T("Invité"));
		break;
	}
	case SourceCategory::Unavailable:
		m_devicesTitle->setText(T("BIENTÔT"));
		m_info->setText(c.missing);
		m_middle->setCurrentIndex(3);
		break;
	}
}

// First UDP port free for an SRT listener (several OBS / vMix at once).
static int freeSrtPort()
{
	for (int p = 9101; p < 9140; ++p) {
		QUdpSocket probe;
		if (probe.bind(QHostAddress::Any, quint16(p)))
			return p;
	}
	return 9101;
}

void AddSourceDialog::refreshObs()
{
	const bool srt = m_obsProto->checkedId() == 1, vmix = m_obsApp->checkedId() == 1;
	// Keep the port while only the software changes.
	int port = m_candidateValue.section(':', 1, 1).toInt();
	if (!m_candidateValue.startsWith(srt ? "srt:" : "rtmp:") || port <= 0)
		port = srt ? freeSrtPort() : freeRtmpPort();
	if (srt) {
		m_obsAddress = catalog::phoneUrl(port) + "?mode=caller&latency=200000";
		m_obsKey.clear();
	} else {
		m_obsAddress = catalog::localUrl("rtmp", port, "/live");
		m_obsKey = "studiospace";
	}
	QString steps;
	if (!vmix && !srt)
		steps = T("1. Dans OBS : <b>Paramètres › Diffusion</b>.<br>2. Service : <b>Personnalisé…</b><br>"
			  "3. Serveur : l'adresse ci-dessous. Clé de stream : <b>studiospace</b>.<br>"
			  "4. <b>OK</b>, puis <b>Démarrer le streaming</b>.");
	else if (!vmix)
		steps = T("1. Dans OBS : <b>Paramètres › Diffusion</b>.<br>2. Service : <b>Personnalisé…</b><br>"
			  "3. Serveur : l'adresse SRT ci-dessous, clé de stream vide.<br>"
			  "4. <b>OK</b>, puis <b>Démarrer le streaming</b>.");
	else if (!srt)
		steps = T("1. Dans vMix : roue dentée à côté de <b>Stream</b>.<br>2. Destination : <b>Custom RTMP Server</b>.<br>"
			  "3. URL : l'adresse ci-dessous. Stream Name or Key : <b>studiospace</b>.<br>"
			  "4. Cliquez <b>Start</b>.");
	else
		steps = T("1. Dans vMix : roue dentée à côté de <b>Stream</b>.<br>2. Destination : <b>SRT</b>, type "
			  "<b>Caller</b>.<br>3. Hostname et port : ceux de l'adresse ci-dessous, latence 200 ms.<br>"
			  "4. Cliquez <b>Start</b>.");
	steps += T("<br><br>Sur un autre ordinateur, il doit être sur le même réseau. Plusieurs OBS ou vMix à la fois : "
		   "ajoutez cette source une fois par ordinateur, chacun reçoit sa propre adresse.");
	m_obsSteps->setText(steps);
	m_netHelp->setText(T("Recevez le programme d'OBS ou de vMix comme un plan de la régie : leurs scènes, leurs "
			     "jeux, leurs habillages arrivent ici, et la régie garde la main sur l'antenne."));
	m_phoneUrl->setText(m_obsAddress);
	m_netKey->setText(T("Clé : ") + m_obsKey);
	m_netKey->setVisible(!srt);
	selectDevice(QString("%1:%2").arg(srt ? "srt" : "rtmp").arg(port), vmix ? QStringLiteral("vMix") : QStringLiteral("OBS"));
}

// What StudioSpace and the system see, to copy and send when a camera is missing.
void AddSourceDialog::showCameraReport()
{
	QString r = QString("StudioSpace %1 (%2)\n").arg(QApplication::applicationVersion(), QStringLiteral(STUDIOSPACE_BUILD));
	for (const SourceCategory &c : m_categories)
		if (c.key == "camera") {
			r += "Module caméra : " + (c.sourceId.isEmpty() ? QString("AUCUN") : c.sourceId) + "\n";
			r += "Caméras proposées par la régie :\n";
			const auto list = catalog::devices(c);
			for (const SourceDevice &d : list)
				r += "  • " + d.name + "\n";
			if (list.isEmpty())
				r += "  (aucune)\n";
		}
	r += platform::cameraReport();
	QDialog dlg(this);
	dlg.setWindowTitle(T("Diagnostic caméras"));
	dlg.resize(640, 520);
	auto *v = new QVBoxLayout(&dlg);
	auto *help = lbl(T("Branchez la caméra, puis envoyez ce texte (bouton Copier) ou une capture de cette fenêtre."), "muted");
	help->setWordWrap(true);
	v->addWidget(help);
	auto *text = new QPlainTextEdit(r);
	text->setReadOnly(true);
	v->addWidget(text, 1);
	auto *row = new QHBoxLayout;
	auto *copy = new QPushButton(T("Copier"));
	copy->setObjectName("primary");
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	row->addStretch();
	row->addWidget(close);
	row->addWidget(copy);
	v->addLayout(row);
	connect(copy, &QPushButton::clicked, &dlg, [r, copy] {
		QGuiApplication::clipboard()->setText(r);
		copy->setText(T("Copié"));
	});
	connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
	dlg.exec();
}

void AddSourceDialog::refreshDevices()
{
	if (m_category < 0)
		return;
	const SourceCategory &c = m_categories[m_category];
	const bool cam = c.key == "camera";
	// macOS: without its permission the cameras give no picture. Ask once, here.
	if (cam && platform::cameraAccess() == platform::CameraAccess::NotAsked) {
		if (m_devSignature != "ask") {
			m_devSignature = "ask";
			m_devices->clear();
			auto *it = new QListWidgetItem(T("Autorisez StudioSpace à utiliser la caméra dans la fenêtre de macOS…"));
			it->setFlags(Qt::NoItemFlags);
			m_devices->addItem(it);
		}
		if (!m_askedCamera) {
			m_askedCamera = true;
			QPointer<AddSourceDialog> self(this);
			platform::requestCameraAccess([self](bool) {
				if (self) {
					self->m_devSignature.clear();
					self->refreshDevices();
				}
			});
		}
		return;
	}
	const auto list = catalog::devices(c);
	QStringList names;
	for (const SourceDevice &d : list)
		names << d.name;
	const QVector<usbhints::Hint> hints = cam ? usbhints::forPlugged(names) : QVector<usbhints::Hint>();
	const bool denied = cam && platform::cameraAccess() == platform::CameraAccess::Denied;

	// Rebuilt only when something changed, so the timer never disturbs a choice.
	QString signature = denied ? "denied|" : "ok|";
	for (const SourceDevice &d : list)
		signature += d.name + "=" + d.value + "|";
	for (const usbhints::Hint &h : hints)
		signature += "?" + h.device + "|";
	if (signature == m_devSignature)
		return;
	m_devSignature = signature;

	m_devices->blockSignals(true);
	m_devices->clear();
	for (const SourceDevice &d : list) {
		auto *it = new QListWidgetItem(d.name);
		it->setData(Qt::UserRole, d.value);
		m_devices->addItem(it);
		if (!m_candidateValue.isEmpty() && d.value == m_candidateValue)
			m_devices->setCurrentItem(it);
	}
	if (list.isEmpty()) {
		auto *it = new QListWidgetItem(T("Rien de trouvé pour l'instant. Vérifiez le câble ou le réseau."));
		it->setFlags(Qt::NoItemFlags);
		m_devices->addItem(it);
	}
	m_devices->blockSignals(false);

	QString help;
	if (denied)
		help += T("<b>macOS empêche StudioSpace de filmer.</b> Cliquez « Autoriser la caméra… », cochez StudioSpace "
			  "dans la liste, puis quittez et rouvrez StudioSpace.") + "<br><br>";
	for (const usbhints::Hint &h : hints)
		help += "<b>" + h.device.toHtmlEscaped() + "</b> · " + h.advice.toHtmlEscaped() + "<br><br>";
	if (cam && list.isEmpty() && hints.isEmpty() && !denied)
		help += usbhints::whenNothing().toHtmlEscaped();
	if (help.endsWith("<br><br>"))
		help.chop(8);
	m_devHelp->setText(help);
	m_devHelp->setVisible(!help.isEmpty());
	m_camSettings->setVisible(denied);
}

void AddSourceDialog::selectDevice(const QString &value, const QString &label)
{
	if (m_category < 0 || value == m_candidateValue)
		return;
	clearCandidate();
	const SourceCategory &c = m_categories[m_category];
	QString id = c.sourceId;
	if (c.key == "media") {
		const QString ext = QFileInfo(value).suffix().toLower();
		if (ext == "png" || ext == "jpg" || ext == "jpeg")
			id = "image_source";
	}
	obs_data_t *settings = catalog::settingsFor(c, value);
	if (id == "image_source")
		obs_data_set_string(settings, "file", value.toUtf8().constData());
	m_candidate = obs_source_create(id.toUtf8().constData(), label.toUtf8().constData(), settings, nullptr);
	obs_data_release(settings);
	if (!m_candidate)
		return;
	// Cameras: 1080p when they have it, never the device's low default.
	if (c.key == "camera" || c.key == "phone")
		camformat::applyBest(m_candidate);
	// Activate the candidate so it plays (cameras and media start when active).
	obs_source_inc_active(m_candidate);
	m_candidateValue = value;
	m_preview->setSource(m_candidate);
	if (m_name->text().isEmpty()) {
		QString nice = label;
		if (c.key == "screen")
			nice = QString(T("Écran %1")).arg(m_devices->currentRow() + 1);
		m_name->setText(nice);
	}
	m_add->setEnabled(true);
}

void AddSourceDialog::addToRegie()
{
	if (!m_candidate)
		return;
	const SourceCategory &c = m_categories[m_category];
	const QString name = m_name->text().trimmed().isEmpty() ? c.label : m_name->text().trimmed();
	obs_source_set_name(m_candidate, name.toUtf8().constData());
	obs_source_dec_active(m_candidate);
	{
		// What it was added as (phone camera or guest share one input type): its icon.
		obs_data_t *p = obs_source_get_private_settings(m_candidate);
		obs_data_set_string(p, "studiospace_kind", c.key.toUtf8().constData());
		obs_data_release(p);
	}
	if (c.key == "micphone") {
		// A wireless microphone: only its voice, a strip of the console, no shot.
		if (GuestHub::instance())
			GuestHub::instance()->requestAudio(m_candidateValue, name);
		m_preview->setSource(nullptr);
		obs_source_release(m_candidate);
		m_candidate = nullptr;
		m_candidateValue.clear();
		m_add->setEnabled(false);
		m_name->clear();
		accept();
		return;
	}
	if (m_makeScene->isChecked())
		m_studio->addShot(name, c.label, m_group->currentText().trimmed(), m_candidate);
	else
		m_studio->addToLibrary(m_candidate);
	m_added = m_candidate;
	if (m_camSound->isVisible() && AudioMixer::instance())
		AudioMixer::instance()->setCameraSound(m_candidate, m_camSound->isChecked());
	if (c.key == "guest" && GuestHub::instance())
		GuestHub::instance()->requestAudio(m_candidateValue, name);
	// The shot's scene now holds the input; drop our reference without removing it.
	m_preview->setSource(nullptr);
	obs_source_release(m_candidate);
	m_candidate = nullptr;
	m_candidateValue.clear();
	m_add->setEnabled(false);
	m_name->clear();
	accept();
}
