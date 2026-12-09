#include "camerabar.h"
#include "i18n.h"
#include "theme.h"
#include "core/camcontrol.h"
#include "core/camlook.h"
#include "core/cinelut.h"
#include "core/studio.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QIcon>
#include <QTimer>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

static QLabel *clbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

static QWidget *ccell(const QString &micro, QWidget *value)
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(2);
	v->addWidget(clbl(micro, "micro"));
	v->addWidget(value);
	return w;
}

// Cameras that speak gain (Canon XC) rather than ISO.
static bool gainMode(const CamState &s) { return s.iso == 0 && s.isos.isEmpty() && !s.gains.isEmpty(); }

static QFrame *csep()
{
	auto *f = new QFrame;
	f->setObjectName("sep");
	f->setFixedWidth(1);
	return f;
}

static QString fstop(double f) { return f > 0 ? QString("f/%1").arg(f, 0, 'g', 2) : "—"; }

QPushButton *CameraBar::valueButton()
{
	auto *b = new QPushButton;
	b->setObjectName("cellBtn");
	b->setCursor(Qt::PointingHandCursor);
	return b;
}

CameraBar::CameraBar(Studio *studio, QWidget *parent) : QFrame(parent), m_studio(studio)
{
	setObjectName("capsule");
	auto *glow = new QGraphicsDropShadowEffect(this);
	glow->setColor(QColor(255, 255, 255, 46));
	glow->setBlurRadius(22);
	glow->setOffset(0, 0);
	setGraphicsEffect(glow);
	auto *outer = new QHBoxLayout(this);
	outer->setContentsMargins(16, 7, 10, 7);
	outer->setSpacing(14);

	m_cam = valueButton();
	m_cam->setToolTip(T("Caméra réglée ici : celle de l'aperçu, ou choisissez-la"));
	outer->addWidget(ccell(T("RÉGLAGES CAMÉRA"), m_cam));
	outer->addWidget(csep());

	m_stack = new QStackedWidget;
	outer->addWidget(m_stack, 1);

	// Page 0: no camera driven for this picture.
	auto *empty = new QWidget;
	auto *eh = new QHBoxLayout(empty);
	eh->setContentsMargins(0, 0, 0, 0);
	m_emptyName = clbl(QString(), "muted");
	eh->addWidget(m_emptyName);
	eh->addStretch();
	auto *link = new QPushButton(T("Relier la caméra"));
	link->setObjectName("pill");
	eh->addWidget(link);
	m_stack->addWidget(empty);
	connect(link, &QPushButton::clicked, this, [this] { configure(m_shot); });

	// Page 1: the camera's message (connecting, unreachable, kit pending).
	auto *msg = new QWidget;
	auto *mh = new QHBoxLayout(msg);
	mh->setContentsMargins(0, 0, 0, 0);
	m_info = clbl(QString(), "muted");
	m_info->setWordWrap(true);
	mh->addWidget(m_info, 1);
	auto *edit = new QPushButton(T("Adresse…"));
	edit->setObjectName("pill");
	mh->addWidget(edit);
	m_stack->addWidget(msg);
	connect(edit, &QPushButton::clicked, this, [this] { configure(m_shot); });

	// Page 2: the settings.
	auto *page = new QWidget;
	auto *h = new QHBoxLayout(page);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(14);
	m_iso = valueButton();
	auto *isoCell = ccell("ISO", m_iso);
	m_isoLabel = isoCell->findChild<QLabel *>();
	h->addWidget(isoCell);
	m_shutter = valueButton();
	h->addWidget(ccell(T("OBTURATEUR"), m_shutter));
	auto *iris = new QWidget;
	auto *ih = new QHBoxLayout(iris);
	ih->setContentsMargins(0, 0, 0, 0);
	ih->setSpacing(4);
	m_irisMinus = valueButton();
	m_irisMinus->setText("−");
	m_irisVal = valueButton();
	m_irisPlus = valueButton();
	m_irisPlus->setText("+");
	ih->addWidget(m_irisMinus);
	ih->addWidget(m_irisVal);
	ih->addWidget(m_irisPlus);
	h->addWidget(ccell("IRIS", iris));
	m_wb = valueButton();
	h->addWidget(ccell(T("BALANCE"), m_wb));
	m_tint = valueButton();
	h->addWidget(ccell(T("TEINTE"), m_tint));
	m_nd = valueButton();
	h->addWidget(ccell("ND", m_nd));
	m_af = valueButton();
	m_af->setText(T("AF auto"));
	h->addWidget(ccell(T("MISE AU POINT"), m_af));
	m_lut = valueButton();
	h->addWidget(ccell("LUT", m_lut));
	h->addWidget(csep());
	m_card = clbl(QString(), "value");
	h->addWidget(ccell(T("CARTE"), m_card));
	m_battery = clbl(QString(), "value");
	h->addWidget(ccell(T("BATTERIE"), m_battery));
	h->addStretch();
	m_presets = new QPushButton(T("Préréglages ▾"));
	m_presets->setObjectName("pill");
	m_presets->setCursor(Qt::PointingHandCursor);
	m_presets->setToolTip(T("Réglages enregistrés : ISO, obturateur, balance, ND et LUT d'un clic, sur cette caméra ou sur toutes"));
	h->addWidget(m_presets);
	connect(m_presets, &QPushButton::clicked, this, [this] { presetsMenu(); });
	m_copy = new QPushButton(T("Copier à toutes"));
	m_copy->setObjectName("pill");
	m_copy->setToolTip(T("ISO, obturateur, balance, teinte et ND copiés sur les autres caméras reliées"));
	h->addWidget(m_copy);
	m_rec = new QPushButton;
	m_rec->setObjectName("pill");
	m_rec->setCursor(Qt::PointingHandCursor);
	m_rec->setToolTip(T("Enregistrer sur la carte de la caméra"));
	h->addWidget(m_rec);
	m_stack->addWidget(page);

	// Menus and buttons.
	auto pick = [this](QPushButton *b, std::function<void(QMenu &)> fill) {
		connect(b, &QPushButton::clicked, this, [this, b, fill] {
			if (!m_link)
				return;
			QMenu menu(this);
			fill(menu);
			menu.exec(b->mapToGlobal(QPoint(0, b->height())));
		});
	};
	pick(m_iso, [this](QMenu &menu) {
		const CamState &s = m_link->state();
		if (gainMode(s)) { // Canon XC: gain in dB
			for (int v : s.gains) {
				QAction *a = menu.addAction(QString("%1%2 dB").arg(v > 0 ? "+" : "").arg(v), this,
							    [this, v] { m_link->set("gain", v); });
				a->setCheckable(true);
				a->setChecked(v == s.gain);
			}
			return;
		}
		QList<int> isos = s.isos;
		if (isos.isEmpty())
			isos = {100, 200, 400, 800, 1250, 1600, 3200, 6400};
		for (int v : isos) {
			QAction *a = menu.addAction(QString::number(v), this, [this, v] { m_link->set("iso", v); });
			a->setCheckable(true);
			a->setChecked(v == s.iso);
		}
	});
	pick(m_shutter, [this](QMenu &menu) {
		const CamState &s = m_link->state();
		if (s.shutterAngleMode) {
			QList<double> angles = s.angles;
			if (angles.isEmpty())
				angles = {90, 144, 172.8, 180, 270, 360};
			for (double v : angles) {
				QAction *a = menu.addAction(QString("%1°").arg(v), this, [this, v] { m_link->set("shutterAngle", v); });
				a->setCheckable(true);
				a->setChecked(std::abs(v - s.shutterAngle) < 0.05);
			}
		} else {
			QList<int> speeds = s.speeds;
			if (speeds.isEmpty())
				speeds = {25, 30, 50, 60, 100, 120};
			for (int v : speeds) {
				QAction *a = menu.addAction(QString("1/%1").arg(v), this, [this, v] { m_link->set("shutterSpeed", v); });
				a->setCheckable(true);
				a->setChecked(v == s.shutterSpeed);
			}
		}
		menu.addSeparator();
		menu.addAction(T("Sans scintillement : 1/50 (courant 50 Hz)"), this, [this] {
			if (m_link->state().shutterAngleMode)
				m_link->set("shutterAngle", 180.0 * 50.0 / 50.0);
			else
				m_link->set("shutterSpeed", 50);
		});
	});
	pick(m_wb, [this](QMenu &menu) {
		const CamState &s = m_link->state();
		menu.addAction(T("Balance auto (viser du blanc)"), this, [this] { m_link->autoWhiteBalance(); });
		menu.addSeparator();
		for (const auto &[k, label] : {std::pair{3200, T("3200 K · tungstène")}, std::pair{4300, T("4300 K · LED chaude")},
					       std::pair{5000, T("5000 K · LED")}, std::pair{5600, T("5600 K · jour")},
					       std::pair{6500, T("6500 K · nuageux")}}) {
			if (k < s.wbMin || k > s.wbMax)
				continue;
			QAction *a = menu.addAction(label, this, [this, k] { m_link->set("wb", k); });
			a->setCheckable(true);
			a->setChecked(k == s.whiteBalance);
		}
		menu.addSeparator();
		menu.addAction(T("Autre valeur…"), this, [this] {
			const CamState &st = m_link->state();
			bool ok = false;
			const int k = QInputDialog::getInt(this, T("Balance des blancs"), T("Température en kelvins"), st.whiteBalance,
							   st.wbMin, st.wbMax, 50, &ok);
			if (ok)
				m_link->set("wb", k);
		});
	});
	pick(m_tint, [this](QMenu &menu) {
		const int t = m_link->state().tint;
		for (int d : {-10, -5, -1, 1, 5, 10})
			menu.addAction(QString("%1%2").arg(d > 0 ? "+" : "").arg(d), this, [this, t, d] { m_link->set("tint", t + d); });
		menu.addSeparator();
		menu.addAction(T("Remettre à 0"), this, [this] { m_link->set("tint", 0); });
	});
	pick(m_nd, [this](QMenu &menu) {
		const CamState &s = m_link->state();
		QList<double> nds = s.nds;
		if (nds.isEmpty())
			nds = {0, 2, 4, 6};
		for (double v : nds) {
			QAction *a = menu.addAction(v == 0 ? T("Sans ND") : QString(T("%1 diaph.")).arg(v), this,
						    [this, v] { m_link->set("nd", v); });
			a->setCheckable(true);
			a->setChecked(std::abs(v - s.nd) < 0.05);
		}
	});
	connect(m_irisMinus, &QPushButton::clicked, this, [this] { if (m_link) m_link->set("irisStep", 1); });
	connect(m_irisPlus, &QPushButton::clicked, this, [this] { if (m_link) m_link->set("irisStep", -1); });
	m_irisMinus->setToolTip(T("Fermer d'un cran (image plus sombre)"));
	m_irisPlus->setToolTip(T("Ouvrir d'un cran (image plus claire)"));
	connect(m_af, &QPushButton::clicked, this, [this] { if (m_link) m_link->autoFocus(); });
	connect(m_lut, &QPushButton::clicked, this, &CameraBar::lutMenu);
	connect(m_rec, &QPushButton::clicked, this, [this] { if (m_link) m_link->record(!m_link->state().recording); });
	connect(m_copy, &QPushButton::clicked, this, &CameraBar::copyToAll);

	connect(m_cam, &QPushButton::clicked, this, [this] {
		QMenu menu(this);
		QAction *f = menu.addAction(T("Suivre l'aperçu"), this, [this] {
			m_pinned = false;
			bindToShot(m_studio->preview());
		});
		f->setCheckable(true);
		f->setChecked(!m_pinned);
		menu.addSeparator();
		const auto &shots = m_studio->shots();
		QStringList seen;
		for (int i = 0; i < shots.size(); ++i) {
			const camcontrol::Address a = camcontrol::address(shots[i].input);
			const QString src = shots[i].input ? QString::fromUtf8(obs_source_get_name(shots[i].input)) : QString();
			if (a.brand.isEmpty() || seen.contains(src))
				continue;
			seen << src;
			menu.addAction(QString("%1  ·  %2").arg(shots[i].name, CameraLink::brandLabel(a.brand)), this, [this, i] {
				m_pinned = true;
				bindToShot(i);
			});
		}
		menu.addSeparator();
		menu.addAction(T("Relier cette caméra…"), this, [this] { configure(m_shot); });
		menu.exec(m_cam->mapToGlobal(QPoint(0, m_cam->height())));
	});
	connect(m_studio, &Studio::previewChanged, this, [this](int i) {
		if (!m_pinned)
			bindToShot(i);
	});
	connect(m_studio, &Studio::shotsChanged, this, [this] { bindToShot(m_pinned ? m_shot : m_studio->preview()); });
	bindToShot(m_studio->preview());
}

void CameraBar::follow(int shot)
{
	m_pinned = true;
	bindToShot(shot);
}

void CameraBar::bindToShot(int shot)
{
	if (m_link)
		disconnect(m_link, nullptr, this, nullptr);
	m_shot = shot;
	const auto &shots = m_studio->shots();
	obs_source_t *src = shot >= 0 && shot < shots.size() ? shots[shot].input : nullptr;
	m_link = camcontrol::link(src);
	if (m_link)
		connect(m_link, &CameraLink::changed, this, &CameraBar::refresh);
	refresh();
}

void CameraBar::refresh()
{
	const auto &shots = m_studio->shots();
	const QString name = m_shot >= 0 && m_shot < shots.size() ? shots[m_shot].name : T("Aucune");
	m_cam->setText(name + "  ▾");
	if (!m_link) {
		m_emptyName->setText(QString(T("%1 n'est pas reliée : reliez une Blackmagic, Canon ou Sony pour régler l'ISO, la balance, l'iris et enregistrer sur sa carte."))
					     .arg(name));
		m_stack->setCurrentIndex(0);
		return;
	}
	const CamState &s = m_link->state();
	if (!s.online) {
		m_info->setText(QString("%1 · %2").arg(CameraLink::brandLabel(m_link->brand()), s.message));
		m_stack->setCurrentIndex(1);
		return;
	}
	m_stack->setCurrentIndex(2);
	if (gainMode(s)) {
		m_isoLabel->setText(T("GAIN"));
		m_iso->setText(QString("%1%2 dB  ▾").arg(s.gain > 0 ? "+" : "").arg(s.gain));
	} else {
		m_isoLabel->setText("ISO");
		m_iso->setText(QString("%1  ▾").arg(s.iso));
	}
	m_shutter->setText((s.shutterAngleMode ? QString("%1°").arg(s.shutterAngle) : QString("1/%1").arg(s.shutterSpeed)) + "  ▾");
	m_irisVal->setText(fstop(s.iris));
	m_wb->setText(QString("%1 K  ▾").arg(s.whiteBalance));
	m_tint->setText(QString("%1%2  ▾").arg(s.tint > 0 ? "+" : "").arg(s.tint));
	m_nd->setText((s.nd <= 0 ? T("Aucun") : QString("%1").arg(s.nd)) + "  ▾");
	{
		const QString look = camlook::current(shotSource());
		m_lut->setText(look.isEmpty() ? (s.lut ? T("● Moniteur") : T("Aucun")) + "  ▾" : camlook::label(look) + "  ▾");
		m_lut->setToolTip(look.isEmpty() ? T("Choisir le look de cette caméra") : QString(T("Look sur l'image : %1")).arg(camlook::label(look)));
	}
	m_card->setText(s.card.isEmpty() ? T("Pas de carte") : QString("%1 · %2").arg(camcontrol::remaining(s.remainingS), s.card));
	m_card->setStyleSheet(s.remainingS >= 0 && s.remainingS < 600 ? "color:#FFC83D" : "");
	if (s.batteryPct >= 0) {
		m_battery->setText(QString("%1 %").arg(s.batteryPct));
		m_battery->setStyleSheet(s.batteryPct < 20 ? "color:#FF3D57" : "");
	} else {
		m_battery->setText(s.power.isEmpty() ? "—" : T("Secteur"));
		m_battery->setStyleSheet("");
	}
	m_rec->setText(s.recording ? T("● REC carte  ") + s.timecode : T("● REC carte"));
	m_rec->setStyleSheet(s.recording ? "background:#FF3D57;border-color:#FF3D57;color:white;" : "color:#FF3D57;");
	m_irisMinus->setEnabled(s.irisControllable);
	m_irisPlus->setEnabled(s.irisControllable);
	m_af->setEnabled(s.focusControllable);
}

QList<CameraLink *> CameraBar::allCameras() const
{
	QList<CameraLink *> list;
	for (const Shot &shot : m_studio->shots()) {
		if (!shot.input || camcontrol::address(shot.input).brand.isEmpty())
			continue;
		CameraLink *l = camcontrol::link(shot.input);
		if (l && !list.contains(l))
			list << l;
	}
	return list;
}

void CameraBar::presetsMenu()
{
	if (!m_link)
		return;
	QMenu menu(this);
	const auto list = camcontrol::presets();
	auto section = [&](const QString &title, bool toAll) {
		menu.addSection(title);
		for (const auto &p : list) {
			menu.addAction(p.builtIn ? p.name : QStringLiteral("★ ") + p.name, this, [this, p, toAll] {
				if (toAll) {
					for (CameraLink *l : allCameras())
						camcontrol::applyPreset(l, p);
				} else {
					camcontrol::applyPreset(m_link, p);
				}
			});
		}
	};
	section(T("Sur cette caméra"), false);
	QMenu *all = menu.addMenu(T("Sur toutes les caméras"));
	for (const auto &p : list)
		all->addAction(p.builtIn ? p.name : QStringLiteral("★ ") + p.name, this, [this, p] {
			for (CameraLink *l : allCameras())
				camcontrol::applyPreset(l, p);
		});
	menu.addSeparator();
	menu.addAction(T("Enregistrer les réglages actuels…"), this, [this] {
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Préréglage caméra"), T("Nom du préréglage :"),
							   QLineEdit::Normal, T("Mon réglage"), &ok).trimmed();
		if (ok && !name.isEmpty() && m_link)
			camcontrol::savePreset(name, m_link->state());
	});
	QMenu *del = nullptr;
	for (const auto &p : list) {
		if (p.builtIn)
			continue;
		if (!del)
			del = menu.addMenu(T("Supprimer un préréglage"));
		del->addAction(p.name, this, [p] { camcontrol::removePreset(p.name); });
	}
	menu.exec(m_presets->mapToGlobal(QPoint(0, m_presets->height())));
}

void CameraBar::copyToAll()
{
	if (!m_link)
		return;
	const CamState s = m_link->state();
	QList<CameraLink *> done{m_link};
	for (const Shot &shot : m_studio->shots()) {
		CameraLink *l = camcontrol::link(shot.input);
		if (!l || done.contains(l) || !l->state().online)
			continue;
		done << l;
		l->set("iso", s.iso);
		l->set("wb", s.whiteBalance);
		l->set("tint", s.tint);
		l->set(s.shutterAngleMode ? "shutterAngle" : "shutterSpeed",
		       s.shutterAngleMode ? QVariant(s.shutterAngle) : QVariant(s.shutterSpeed));
		l->set("nd", s.nd);
	}
}

void CameraBar::configure(int shot)
{
	const auto &shots = m_studio->shots();
	if (shot < 0 || shot >= shots.size() || !shots[shot].input)
		return;
	obs_source_t *src = shots[shot].input;
	const camcontrol::Address now = camcontrol::address(src);
	QDialog dlg(this);
	dlg.setWindowTitle(T("Relier la caméra"));
	auto *v = new QVBoxLayout(&dlg);
	v->addWidget(clbl(QString(T("Caméra de « %1 »")).arg(shots[shot].name), "title"));
	auto *form = new QFormLayout;
	auto *brand = new QComboBox;
	brand->addItem(T("Aucune (pas de pilotage)"), QString());
	for (const QString &b : CameraLink::brands())
		brand->addItem(CameraLink::brandLabel(b), b);
	brand->setCurrentIndex(std::max(0, brand->findData(now.brand)));
	auto *host = new QLineEdit(now.host);
	host->setPlaceholderText(T("ex. 192.168.1.50 ou studio-camera-6k-pro.local"));
	form->addRow(T("Marque"), brand);
	form->addRow(T("Adresse réseau"), host);
	v->addLayout(form);
	auto *help = clbl(QString(), "muted");
	help->setWordWrap(true);
	help->setMinimumWidth(460);
	auto updateHelp = [brand, help] {
		const QString b = brand->currentData().toString();
		help->setText(b == "blackmagic"   ? T("Blackmagic : câble réseau (ou adaptateur USB-C vers Ethernet). Dans Blackmagic Camera Setup, "
							"onglet réseau, activez l'accès réseau (Web media manager). L'adresse est celle affichée par Camera Setup.")
			      : b == "canon" ? T("Canon C70, C80, C400, C300 III, C500 II, XF605, CR-N : menu Réseau > protocole XC (mise à jour Canon si absent), câble Ethernet, adresse fixe. Avec un mot de passe : nom:motdepasse@192.168.1.50.")
			      : b == "sony"  ? T("Sony FX3, FX30, FX6, FR7… : menu Réseau > « Commande à distance PC », câble Ethernet ou USB.")
			      : b == "demo"  ? T("Une caméra imaginaire, pour essayer la barre sans matériel.")
					     : QString());
	};
	updateHelp();
	connect(brand, &QComboBox::currentIndexChanged, &dlg, updateHelp);
	v->addWidget(help);
	// Automatic search: Blackmagic and Canon cameras on the network, one click fills the form.
	auto *searchRow = new QHBoxLayout;
	auto *search = new QPushButton(T("Chercher les caméras sur le réseau"));
	search->setObjectName("pill");
	search->setCursor(Qt::PointingHandCursor);
	auto *searchInfo = clbl(QString(), "muted");
	searchRow->addWidget(search);
	searchRow->addWidget(searchInfo, 1);
	v->addLayout(searchRow);
	auto *foundList = new QListWidget;
	foundList->setMinimumHeight(110);
	foundList->hide();
	v->addWidget(foundList);
	auto *finder = new CineFinder(&dlg);
	connect(finder, &CineFinder::foundOne, &dlg, [foundList](const FoundCine &c) {
		auto *it = new QListWidgetItem(QString("%1   ·   %2   ·   %3").arg(c.name, CameraLink::brandLabel(c.brand), c.host));
		it->setData(Qt::UserRole, c.brand);
		it->setData(Qt::UserRole + 1, c.host);
		foundList->addItem(it);
		foundList->show();
	});
	auto *tick = new QTimer(&dlg);
	connect(tick, &QTimer::timeout, &dlg, [finder, searchInfo] {
		searchInfo->setText(QString(T("Recherche… %1 %")).arg(finder->progress()));
	});
	connect(finder, &CineFinder::finished, &dlg, [finder, searchInfo, search, tick] {
		tick->stop();
		search->setEnabled(true);
		searchInfo->setText(finder->found().isEmpty()
					    ? T("Aucune caméra trouvée : vérifiez le câble réseau et l'accès réseau dans la caméra.")
					    : QString(T("%1 caméra(s) trouvée(s) : cliquez pour la relier.")).arg(finder->found().size()));
	});
	connect(search, &QPushButton::clicked, &dlg, [finder, search, foundList, tick, searchInfo] {
		foundList->clear();
		search->setEnabled(false);
		searchInfo->setText(T("Recherche…"));
		tick->start(300);
		finder->search();
	});
	connect(foundList, &QListWidget::itemClicked, &dlg, [brand, host](QListWidgetItem *it) {
		brand->setCurrentIndex(std::max(0, brand->findData(it->data(Qt::UserRole).toString())));
		host->setText(it->data(Qt::UserRole + 1).toString());
	});
	if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERAS_TEST"))
		QTimer::singleShot(300, search, &QPushButton::click);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	v->addWidget(buttons);
	buttons->button(QDialogButtonBox::Ok)->setText(T("Relier"));
	buttons->button(QDialogButtonBox::Ok)->setIcon(QIcon());
	buttons->button(QDialogButtonBox::Cancel)->setIcon(QIcon());
	buttons->button(QDialogButtonBox::Cancel)->setText(T("Annuler"));
	dlg.setStyleSheet(theme::styleSheet() +
			  QString("QDialog{background:%1;} QComboBox,QLineEdit{background:%2;color:white;"
				  "border:1px solid rgba(255,255,255,0.28);border-radius:10px;padding:6px 10px;}"
				  "QListWidget{background:%2;color:white;border:1px solid rgba(255,255,255,0.18);border-radius:10px;padding:4px;}"
				  "QListWidget::item{padding:7px;border-radius:7px;} QListWidget::item:hover,QListWidget::item:selected{background:rgba(26,91,255,0.45);}"
				  "QDialogButtonBox QPushButton{background:%2;color:white;border:1px solid rgba(255,255,255,0.28);border-radius:14px;padding:7px 18px;font-weight:600;}"
				  "QDialogButtonBox QPushButton:default{background:#1A5BFF;border-color:#1A5BFF;}")
				  .arg(theme::Night.name(), theme::NightLight.name()));
	if (dlg.exec() != QDialog::Accepted)
		return;
	camcontrol::setAddress(src, {brand->currentData().toString(), host->text().trimmed()});
	bindToShot(shot);
}

obs_source_t *CameraBar::shotSource() const
{
	const auto &shots = m_studio->shots();
	return m_shot >= 0 && m_shot < shots.size() ? shots[m_shot].input : nullptr;
}

// LUT: the camera's own monitor LUT (Blackmagic) and the look put on its
// picture in the régie (one of the cinema LUTs or a .cube file), for this
// camera or every camera.
void CameraBar::lutMenu()
{
	obs_source_t *src = shotSource();
	if (!src)
		return;
	const QString now = camlook::current(src);
	QMenu menu(this);
	if (m_link && m_link->brand() == "blackmagic") {
		QAction *mon = menu.addAction(T("LUT du moniteur de la caméra"));
		mon->setCheckable(true);
		mon->setChecked(m_link->state().lut);
		connect(mon, &QAction::triggered, this, [this](bool on) { if (m_link) m_link->set("lut", on); });
		menu.addSeparator();
	}
	menu.addAction(T("LOOK SUR L'IMAGE (antenne et enregistrement)"))->setEnabled(false);
	auto add = [&](QMenu *m, const QString &label, const QString &look) {
		QAction *a = m->addAction(label);
		a->setCheckable(true);
		a->setChecked(now == look);
		connect(a, &QAction::triggered, this, [this, look] {
			camlook::set(shotSource(), look);
			refresh();
		});
	};
	add(&menu, T("Aucun"), QString());
	for (const cinelut::Look &l : cinelut::looks())
		add(&menu, T(l.name.toUtf8().constData()), l.id);
	menu.addAction(T("Fichier .cube…"), this, [this] {
		const QString f = QFileDialog::getOpenFileName(this, T("Fichier LUT"), {}, T("LUT (*.cube *.CUBE *.png)"));
		if (!f.isEmpty()) {
			camlook::set(shotSource(), "file:" + f);
			refresh();
		}
	});
	menu.addSeparator();
	menu.addAction(T("Mettre ce look sur toutes les caméras"), this, [this, now] {
		for (const Shot &sh : m_studio->shots())
			if (sh.input)
				camlook::set(sh.input, now);
		refresh();
	});
	menu.exec(m_lut->mapToGlobal(QPoint(0, m_lut->height())));
}
