#include "ptzdialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include "core/camfinder.h"
#include "core/ndi.h"
#include "core/ptz.h"
#include "core/studio.h"
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

static QLabel *plbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

PtzDialog::PtzDialog(Studio *studio, QWidget *parent) : QDialog(parent), m_studio(studio), m_ptz(new Ptz(this))
{
	setWindowTitle(T("Caméras PTZ"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#screen { background: #000; border: 2px solid #22C55E; border-radius: 14px; }
QPushButton#pad { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; font-size: 20px; font-weight: 700; }
QPushButton#pad:pressed { background: #1A5BFF; border-color: #1A5BFF; }
QPushButton#padCenter { background: #1A5BFF; border: none; border-radius: 30px; font-size: 11px; font-weight: 700; }
QPushButton#preset { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 10px 0; font-weight: 700; }
QPushButton#preset:hover { border-color: #7EA6FF; }
QPushButton#preset[store="true"] { border: 1px dashed #FFD60A; color: #FFD60A; }
QPushButton#store { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 6px 12px; font-weight: 600; }
QPushButton#store:checked { background: #FFD60A; border-color: #FFD60A; color: #070B24; }
QComboBox, QLineEdit, QSpinBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
)");
	resize(1120, 700);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);

	auto *head = new QHBoxLayout;
	head->addWidget(plbl(T("Caméras <b>PTZ</b>"), "h1"));
	head->addStretch();
	head->addWidget(plbl(T("Caméra"), "muted"));
	m_camera = new QComboBox;
	m_camera->setMinimumWidth(240);
	head->addWidget(m_camera);
	root->addLayout(head);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(18);

	// Left: what the camera sees, live.
	auto *left = new QVBoxLayout;
	auto *screen = new QFrame;
	screen->setObjectName("screen");
	auto *sv = new QVBoxLayout(screen);
	sv->setContentsMargins(4, 4, 4, 4);
	m_view = new SourceDisplay;
	m_view->setMinimumSize(560, 315);
	sv->addWidget(m_view);
	left->addWidget(screen, 1);
	m_state = plbl("", "muted");
	m_state->setWordWrap(true);
	left->addWidget(m_state);
	cols->addLayout(left, 3);

	// Right: pad, zoom, presets.
	auto *card = new QFrame;
	card->setObjectName("card");
	auto *cv = new QVBoxLayout(card);
	cv->setContentsMargins(18, 16, 18, 16);
	cv->setSpacing(12);
	cv->addWidget(plbl(T("DÉPLACER"), "eyebrow"));

	auto *pad = new QGridLayout;
	pad->setSpacing(8);
	const struct {
		int r, c;
		const char *text;
		float pan, tilt;
	} dirs[] = {{0, 0, "↖", -1, 1}, {0, 1, "▲", 0, 1}, {0, 2, "↗", 1, 1},  {1, 0, "◀", -1, 0},
		    {1, 2, "▶", 1, 0},   {2, 0, "↙", -1, -1}, {2, 1, "▼", 0, -1}, {2, 2, "↘", 1, -1}};
	for (const auto &d : dirs) {
		auto *b = new QPushButton(QString::fromUtf8(d.text));
		b->setObjectName("pad");
		b->setFixedSize(60, 60);
		b->setAutoRepeat(false);
		const float pan = d.pan, tilt = d.tilt;
		connect(b, &QPushButton::pressed, this, [this, pan, tilt] { m_ptz->move(pan * speed(), tilt * speed()); });
		connect(b, &QPushButton::released, this, [this] { m_ptz->move(0, 0); });
		pad->addWidget(b, d.r, d.c);
	}
	auto *af = new QPushButton(T("MAP\nauto"));
	af->setObjectName("padCenter");
	af->setFixedSize(60, 60);
	af->setToolTip(T("Mise au point automatique"));
	connect(af, &QPushButton::clicked, this, [this] { m_ptz->autoFocus(); });
	pad->addWidget(af, 1, 1);
	auto *padRow = new QHBoxLayout;
	padRow->addLayout(pad);
	padRow->addSpacing(16);
	auto *zoomCol = new QVBoxLayout;
	zoomCol->setSpacing(8);
	auto *zin = new QPushButton(T("＋"));
	auto *zout = new QPushButton(T("－"));
	for (QPushButton *z : {zin, zout}) {
		z->setObjectName("pad");
		z->setFixedSize(60, 92);
	}
	zin->setToolTip(T("Zoom avant (maintenir)"));
	zout->setToolTip(T("Zoom arrière (maintenir)"));
	connect(zin, &QPushButton::pressed, this, [this] { m_ptz->zoom(speed()); });
	connect(zout, &QPushButton::pressed, this, [this] { m_ptz->zoom(-speed()); });
	connect(zin, &QPushButton::released, this, [this] { m_ptz->zoom(0); });
	connect(zout, &QPushButton::released, this, [this] { m_ptz->zoom(0); });
	zoomCol->addWidget(zin);
	zoomCol->addWidget(zout);
	padRow->addLayout(zoomCol);
	padRow->addStretch();
	cv->addLayout(padRow);

	auto *sp = new QHBoxLayout;
	sp->addWidget(plbl(T("Lent"), "muted"));
	m_speed = new QSlider(Qt::Horizontal);
	m_speed->setRange(5, 100);
	m_speed->setValue(45);
	sp->addWidget(m_speed, 1);
	sp->addWidget(plbl(T("Rapide"), "muted"));
	cv->addLayout(sp);

	auto *ph = new QHBoxLayout;
	ph->addWidget(plbl(T("POSITIONS MÉMORISÉES"), "eyebrow"));
	ph->addStretch();
	m_store = new QPushButton(T("Mémoriser"));
	m_store->setObjectName("store");
	m_store->setCheckable(true);
	m_store->setToolTip(T("Cadrez, appuyez sur « Mémoriser », puis sur un numéro."));
	ph->addWidget(m_store);
	cv->addLayout(ph);
	auto *presets = new QGridLayout;
	presets->setSpacing(8);
	QVector<QPushButton *> presetButtons;
	for (int i = 0; i < 8; ++i) {
		auto *p = new QPushButton(QString::number(i + 1));
		p->setObjectName("preset");
		p->setCursor(Qt::PointingHandCursor);
		connect(p, &QPushButton::clicked, this, [this, i] {
			const bool store = m_store->isChecked();
			m_ptz->preset(i, store);
			m_state->setText(store ? QString(T("Position %1 mémorisée.")).arg(i + 1)
					       : QString(T("Position %1 rappelée.")).arg(i + 1));
			m_store->setChecked(false);
		});
		presets->addWidget(p, i / 4, i % 4);
		presetButtons << p;
	}
	connect(m_store, &QPushButton::toggled, this, [presetButtons](bool on) {
		for (QPushButton *p : presetButtons) {
			p->setProperty("store", on);
			p->style()->unpolish(p);
			p->style()->polish(p);
		}
	});
	cv->addLayout(presets);

	cv->addSpacing(4);
	cv->addWidget(plbl(T("COMMANDE DE LA CAMÉRA"), "eyebrow"));
	m_protocol = new QComboBox;
	m_protocol->addItem(T("Aucune (caméra fixe)"), PtzSettings::None);
	m_protocol->addItem(T("NDI (par l'image, rien à régler)"), PtzSettings::Ndi);
	m_protocol->addItem(T("VISCA sur IP (Sony, BirdDog, Panasonic…)"), PtzSettings::ViscaIp);
	m_protocol->addItem(T("VISCA UDP (PTZOptics, Lumens…)"), PtzSettings::ViscaUdp);
	cv->addWidget(m_protocol);
	auto *addr = new QHBoxLayout;
	m_host = new QLineEdit;
	m_host->setPlaceholderText(T("Adresse IP de la caméra, ex. 192.168.1.50"));
	m_port = new QSpinBox;
	m_port->setRange(1, 65535);
	m_port->setValue(52381);
	addr->addWidget(m_host, 1);
	addr->addWidget(m_port);
	m_search = new QPushButton(T("Rechercher"));
	m_search->setObjectName("store");
	m_search->setToolTip(T("Trouve les caméras PTZ et IP du réseau, sans taper d'adresse."));
	addr->addWidget(m_search);
	cv->addLayout(addr);
	m_finder = new CamFinder(this);
	connect(m_search, &QPushButton::clicked, this, [this] {
		m_search->setEnabled(false);
		m_search->setText(T("Recherche…"));
		m_finder->search();
	});
	connect(m_finder, &CamFinder::finished, this, [this] {
		m_search->setEnabled(true);
		m_search->setText(T("Rechercher"));
		const QVector<FoundCamera> &found = m_finder->found();
		if (found.isEmpty()) {
			m_state->setText(T("Aucune caméra n'a répondu. Vérifiez qu'elle est sur le même réseau que l'ordinateur."));
			return;
		}
		QMenu menu(this);
		for (const FoundCamera &c : found)
			menu.addAction(QString("%1 · %2%3").arg(c.name, c.ip, c.kind == "visca" ? " · VISCA" : " · ONVIF"), this,
				       [this, c] {
					       // ONVIF-only cameras: VISCA UDP is the usual way to move them.
					       const QSignalBlocker b1(m_protocol), b2(m_port);
					       m_protocol->setCurrentIndex(m_protocol->findData(
						       c.kind == "visca" ? PtzSettings::ViscaIp : PtzSettings::ViscaUdp));
					       m_port->setValue(c.kind == "visca" ? 52381 : 1259);
					       m_host->setText(c.ip);
					       saveSettings();
				       });
		menu.exec(m_search->mapToGlobal(QPoint(0, m_search->height())));
	});

	// Shots of this camera: the position each one goes to in preview.
	cv->addSpacing(6);
	cv->addWidget(plbl(T("POSITION PAR PLAN"), "eyebrow"));
	auto *shotHelp = plbl(T("Quand le plan passe en aperçu, la caméra y va toute seule (jamais pendant qu'elle est à l'antenne)."), "muted");
	shotHelp->setWordWrap(true);
	cv->addWidget(shotHelp);
	m_shotBox = new QVBoxLayout;
	m_shotBox->setSpacing(6);
	cv->addLayout(m_shotBox);
	connect(m_protocol, &QComboBox::currentIndexChanged, this, [this] {
		const int p = m_protocol->currentData().toInt();
		if (p == PtzSettings::ViscaIp && m_port->value() == 1259)
			m_port->setValue(52381);
		if (p == PtzSettings::ViscaUdp && m_port->value() == 52381)
			m_port->setValue(1259);
		saveSettings();
	});
	connect(m_host, &QLineEdit::editingFinished, this, &PtzDialog::saveSettings);
	connect(m_port, &QSpinBox::editingFinished, this, &PtzDialog::saveSettings);
	cv->addStretch();
	cols->addWidget(card, 2);
	root->addLayout(cols, 1);

	auto *foot = new QHBoxLayout;
	foot->addWidget(plbl(T("Astuce : les flèches du pavé se maintiennent, la caméra s'arrête quand vous lâchez."),
			     "muted"));
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);

	// Cameras: one entry per input with a picture, NDI and controllable ones first.
	QVector<QPair<QString, obs_source_t *>> list;
	for (const Shot &s : m_studio->shots()) {
		if (!s.input || !(obs_source_get_output_flags(s.input) & OBS_SOURCE_VIDEO))
			continue;
		bool seen = false;
		for (const auto &e : list)
			seen = seen || e.second == s.input;
		if (!seen)
			list.append({s.name, s.input});
	}
	std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
		return Ptz::controllable(a.second) > Ptz::controllable(b.second);
	});
	for (const auto &e : list) {
		m_camera->addItem((Ptz::controllable(e.second) ? "● " : "") + e.first);
		m_cameras << e.second;
	}
	connect(m_camera, &QComboBox::currentIndexChanged, this, &PtzDialog::selectCamera);
	if (!m_cameras.isEmpty())
		selectCamera(0);
	else
		m_state->setText(T("Ajoutez d'abord une caméra (touche A)."));
}

float PtzDialog::speed() const { return m_speed->value() / 100.0f; }

void PtzDialog::selectCamera(int i)
{
	if (i < 0 || i >= m_cameras.size())
		return;
	obs_source_t *cam = m_cameras[i];
	m_view->setSource(cam);
	const PtzSettings s = Ptz::settings(cam);
	const QSignalBlocker b1(m_protocol), b2(m_host), b3(m_port);
	m_protocol->setCurrentIndex(std::max(0, m_protocol->findData(s.protocol)));
	m_host->setText(s.host);
	m_port->setValue(s.port);
	const bool visca = s.protocol == PtzSettings::ViscaIp || s.protocol == PtzSettings::ViscaUdp;
	m_host->setEnabled(visca);
	m_port->setEnabled(visca);
	m_ptz->setCamera(cam);
	rebuildShotPresets();
	if (s.protocol == PtzSettings::Ndi)
		m_state->setText(ndi::available() ? T("Caméra NDI : les commandes passent par le réseau NDI.")
						  : ndi::missingText());
	else if (visca)
		m_state->setText(s.host.isEmpty() ? T("Indiquez l'adresse IP de la caméra.")
						  : QString(T("Commandes VISCA envoyées à %1:%2.")).arg(s.host).arg(s.port));
	else
		m_state->setText(T("Cette caméra ne bouge pas. Si c'est une PTZ, choisissez comment la commander."));
}

void PtzDialog::saveSettings()
{
	const int i = m_camera->currentIndex();
	if (i < 0 || i >= m_cameras.size())
		return;
	PtzSettings s;
	s.protocol = PtzSettings::Protocol(m_protocol->currentData().toInt());
	s.host = m_host->text().trimmed();
	s.port = m_port->value();
	Ptz::setSettings(m_cameras[i], s);
	selectCamera(i);
}

void PtzDialog::rebuildShotPresets()
{
	while (QLayoutItem *it = m_shotBox->takeAt(0)) {
		if (QLayout *l = it->layout())
			while (QLayoutItem *c = l->takeAt(0)) {
				delete c->widget();
				delete c;
			}
		delete it->widget();
		delete it;
	}
	const int ci = m_camera->currentIndex();
	if (ci < 0 || ci >= m_cameras.size())
		return;
	obs_source_t *cam = m_cameras[ci];
	for (const Shot &shot : m_studio->shots()) {
		if (shot.input != cam)
			continue;
		auto *row = new QHBoxLayout;
		row->addWidget(plbl(shot.name, "muted"), 1);
		auto *box = new QComboBox;
		box->addItem(T("Ne bouge pas"), -1);
		for (int i = 0; i < 8; ++i)
			box->addItem(QString(T("Position %1")).arg(i + 1), i);
		box->setCurrentIndex(std::max(0, box->findData(Ptz::shotPreset(cam, shot.name))));
		const QString name = shot.name;
		connect(box, &QComboBox::currentIndexChanged, this,
			[cam, name, box](int) { Ptz::setShotPreset(cam, name, box->currentData().toInt()); });
		row->addWidget(box);
		m_shotBox->addLayout(row);
	}
}
