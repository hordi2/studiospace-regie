#include "addsourcedialog.h"
#include "i18n.h"
#include "core/appsettings.h"
#include "core/guests.h"
#include "qr.h"
#include "core/studio.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

// Port the phones send to, chosen in the settings (9000 by default).
static int phonePort() { return appsettings::get("telephone/port", 9000).toInt(); }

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
	auto *refresh = new QPushButton(T("Rechercher à nouveau"));
	refresh->setObjectName("pill");
	dv->addWidget(refresh, 0, Qt::AlignLeft);
	m_middle->addWidget(devPage);

	auto *filePage = new QWidget;
	auto *fv = new QVBoxLayout(filePage);
	fv->setContentsMargins(0, 0, 0, 0);
	fv->addWidget(lbl(T("Choisissez une vidéo, une photo ou un fichier son. Il passera en boucle."), "muted"));
	auto *pick = new QPushButton(T("Choisir un fichier…"));
	pick->setObjectName("pill");
	fv->addWidget(pick, 0, Qt::AlignLeft);
	fv->addStretch();
	m_middle->addWidget(filePage);

	auto *phonePage = new QWidget;
	auto *pv = new QVBoxLayout(phonePage);
	pv->setContentsMargins(0, 0, 0, 0);
	pv->addWidget(lbl(T("Dans l'appli Larix Broadcaster (gratuite), un boîtier ou un logiciel qui envoie en SRT, "
			  "entrez cette adresse. L'appareil et la régie doivent être sur le même réseau."),
			  "muted"));
	m_phoneUrl = lbl("", "code");
	m_phoneUrl->setTextInteractionFlags(Qt::TextSelectableByMouse);
	pv->addWidget(m_phoneUrl);
	pv->addWidget(lbl(T("L'image apparaît dans l'aperçu dès que le téléphone envoie."), "muted"));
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
	rv->addWidget(lbl(T("Onglet"), "muted"));
	m_group = new QComboBox;
	m_group->setEditable(true);
	m_group->addItems(QStringList{T("Plans")} + studio->groups());
	rv->addWidget(m_group);
	rv->addStretch();
	m_add = new QPushButton(T("Ajouter à la régie"));
	m_add->setObjectName("primary");
	m_add->setEnabled(false);
	rv->addWidget(m_add);
	cols->addWidget(right);
	root->addLayout(cols, 1);

	connect(m_kinds, &QListWidget::currentRowChanged, this, &AddSourceDialog::selectCategory);
	connect(refresh, &QPushButton::clicked, this, &AddSourceDialog::refreshDevices);
	connect(m_devices, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
		if (it)
			selectDevice(it->data(Qt::UserRole).toString(), it->text());
	});
	connect(pick, &QPushButton::clicked, this, [this] {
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
	switch (c.kind) {
	case SourceCategory::Devices:
		m_devicesTitle->setText(c.key == "ndi" ? "CAMÉRAS NDI TROUVÉES SUR LE RÉSEAU"
					: c.key == "screen" ? "ÉCRANS DE CET ORDINATEUR"
							    : T("CAMÉRAS BRANCHÉES"));
		m_middle->setCurrentIndex(0);
		refreshDevices();
		break;
	case SourceCategory::File:
		m_devicesTitle->setText(T("FICHIER"));
		m_middle->setCurrentIndex(1);
		break;
	case SourceCategory::Network:
		m_devicesTitle->setText(T("ADRESSE À ENTRER DANS L'ENCODEUR"));
		m_phoneUrl->setText(catalog::phoneUrl(phonePort()));
		m_middle->setCurrentIndex(2);
		selectDevice(QString::number(phonePort()), T("Encodeur SRT"));
		break;
	case SourceCategory::Guest: {
		const bool cam = c.key == "phone";
		m_devicesTitle->setText(cam ? T("SCANNEZ AVEC LE TÉLÉPHONE") : T("LIEN POUR L'INVITÉ"));
		const QString room = guests::newRoom();
		const QString link = GuestHub::instance() ? GuestHub::instance()->linkFor(room, cam) : room;
		m_guestLink->setText(link);
		m_guestQr->setPixmap(QPixmap::fromImage(qrImage(link, 180)));
		m_guestHelp->setText(cam ? T("Sur le téléphone, ouvrez l'appareil photo et visez ce code. La page s'ouvre : "
					     "choisissez 720p, 1080p ou 4K et touchez « Connecter la caméra ». Rien à installer.")
					 : T("Envoyez ce lien à l'invité (WhatsApp, e-mail…). Il l'ouvre sur son téléphone ou son "
					     "ordinateur, autorise la caméra et le micro, et apparaît ici. Rien à installer."));
		m_guestVoice->setText(cam ? T("Sur le même Wi-Fi, l'image va directement du téléphone à la régie. Branchez le "
					      "téléphone et posez-le sur un pied.")
					  : T("Sa voix arrive dans la console, toujours dans le mix. Il entend le studio, sans écho."));
		m_middle->setCurrentIndex(4);
		selectDevice(room, cam ? T("Téléphone") : T("Invité"));
		break;
	}
	case SourceCategory::Unavailable:
		m_devicesTitle->setText(T("BIENTÔT"));
		m_info->setText(c.missing);
		m_middle->setCurrentIndex(3);
		break;
	}
}

void AddSourceDialog::refreshDevices()
{
	m_devices->clear();
	if (m_category < 0)
		return;
	const auto list = catalog::devices(m_categories[m_category]);
	for (const SourceDevice &d : list) {
		auto *it = new QListWidgetItem(d.name);
		it->setData(Qt::UserRole, d.value);
		m_devices->addItem(it);
	}
	if (list.isEmpty()) {
		auto *it = new QListWidgetItem(T("Rien de trouvé pour l'instant. Vérifiez le câble ou le réseau."));
		it->setFlags(Qt::NoItemFlags);
		m_devices->addItem(it);
	}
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
	m_studio->addShot(name, c.label, m_group->currentText().trimmed(), m_candidate);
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
