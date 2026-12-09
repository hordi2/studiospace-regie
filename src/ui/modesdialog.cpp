#include "modesdialog.h"
#include "core/subjecttrack.h"
#include "i18n.h"
#include "core/habillage.h"
#include "core/modes.h"
#include "core/studio.h"
#include "theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

static QLabel *mlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

ModesDialog::ModesDialog(Modes *modes, QWidget *parent) : QDialog(parent), m_modes(modes)
{
	setWindowTitle(T("Modes"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { background: #0D1846; border-radius: 14px; padding: 14px 16px; margin-bottom: 8px; font-family: "Sora"; font-weight: 600; }
QListWidget::item:selected { background: #1A5BFF; }
QFrame#editor { background: #0D1846; border-radius: 16px; }
QLineEdit, QComboBox { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QLabel#formLabel { color: #8A95C9; font-size: 12px; }
QPushButton#use { background: #1A5BFF; border: none; border-radius: 14px; padding: 10px 18px; font-weight: 700; }
QPushButton#use:disabled { background: rgba(26,91,255,0.35); color: rgba(255,255,255,0.7); }
QPushButton#remove { background: transparent; border: none; color: rgba(255,255,255,0.5); }
QPushButton#remove:hover { color: #FF3D57; }
)");
	resize(1000, 640);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(mlbl(T("<b>Modes</b> de la régie"), "h1"));
	head->addStretch();
	head->addWidget(mlbl(T("Même interface partout · un mode change seulement les réglages de départ"), "muted"));
	root->addLayout(head);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);
	auto *left = new QVBoxLayout;
	left->addWidget(mlbl(T("MODES"), "eyebrow"));
	m_list = new QListWidget;
	m_list->setFixedWidth(260);
	connect(m_list, &QListWidget::currentRowChanged, this, [this](int r) {
		if (r >= 0) {
			m_selected = r;
			buildEditor(r);
		}
	});
	left->addWidget(m_list, 1);
	auto *dup = new QPushButton(T("+ Nouveau mode (copie)"));
	dup->setObjectName("pill");
	connect(dup, &QPushButton::clicked, this, [this] {
		m_selected = m_modes->duplicate(m_selected);
		rebuildList();
	});
	left->addWidget(dup);
	cols->addLayout(left);

	auto *editor = new QFrame;
	editor->setObjectName("editor");
	auto *ev = new QVBoxLayout(editor);
	ev->setContentsMargins(20, 16, 20, 16);
	m_editor = new QWidget;
	ev->addWidget(m_editor, 1);
	cols->addWidget(editor, 1);
	root->addLayout(cols, 1);

	auto *foot = new QHBoxLayout;
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);

	m_selected = m_modes->currentIndex();
	rebuildList();
}

void ModesDialog::rebuildList()
{
	m_list->blockSignals(true);
	m_list->clear();
	const auto &list = m_modes->list();
	for (int i = 0; i < list.size(); ++i) {
		QString text = T(list[i].name);
		if (i == m_modes->currentIndex())
			text += "   ●";
		auto *item = new QListWidgetItem(text);
		item->setToolTip(list[i].builtin ? T("Mode prédéfini (modifiable)") : T("Mode de l'équipe"));
		m_list->addItem(item);
	}
	m_selected = std::clamp(m_selected, 0, int(list.size()) - 1);
	m_list->setCurrentRow(m_selected);
	m_list->blockSignals(false);
	buildEditor(m_selected);
}

void ModesDialog::buildEditor(int i)
{
	delete m_editor->layout();
	for (QObject *c : m_editor->children())
		if (c->isWidgetType())
			delete c;
	auto *outer = new QVBoxLayout(m_editor);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->setSpacing(12);
	const Mode m = m_modes->list()[i];

	auto *head = new QHBoxLayout;
	auto *title = mlbl(m.builtin ? T("MODE PRÉDÉFINI") : T("MODE DE L'ÉQUIPE"), "eyebrow");
	head->addWidget(title);
	head->addStretch();
	auto *use = new QPushButton(i == m_modes->currentIndex() ? T("Mode utilisé") : T("Utiliser ce mode"));
	use->setObjectName("use");
	use->setEnabled(i != m_modes->currentIndex());
	connect(use, &QPushButton::clicked, this, [this, i] {
		m_modes->apply(i);
		QTimer::singleShot(0, this, &ModesDialog::rebuildList);
	});
	head->addWidget(use);
	outer->addLayout(head);

	auto *form = new QFormLayout;
	form->setHorizontalSpacing(14);
	form->setVerticalSpacing(10);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	outer->addLayout(form);

	auto apply = [this, i](auto set) {
		Mode cur = m_modes->list()[i];
		set(cur);
		m_modes->update(i, cur);
	};

	auto *name = new QLineEdit(m.name);
	connect(name, &QLineEdit::textEdited, this, [this, apply, i](const QString &t) {
		apply([&](Mode &c) { c.name = t; });
		if (QListWidgetItem *it = m_list->item(i))
			it->setText(t + (i == m_modes->currentIndex() ? "   ●" : ""));
	});
	form->addRow(mlbl(T("Nom"), "formLabel"), name);
	auto *desc = new QLineEdit(m.description);
	connect(desc, &QLineEdit::textEdited, this, [apply](const QString &t) { apply([&](Mode &c) { c.description = t; }); });
	form->addRow(mlbl(T("Description"), "formLabel"), desc);

	auto *trans = new QComboBox;
	for (const TransitionKind &k : Studio::transitionKinds())
		trans->addItem(k.label, k.id);
	trans->setCurrentIndex(std::max(0, trans->findData(m.transition)));
	connect(trans, &QComboBox::currentIndexChanged, this,
		[apply, trans](int) { apply([&](Mode &c) { c.transition = trans->currentData().toString(); }); });
	form->addRow(mlbl(T("Transition"), "formLabel"), trans);

	auto *durRow = new QHBoxLayout;
	auto *dur = new QSlider(Qt::Horizontal);
	dur->setRange(2, 30);
	dur->setValue(m.durationMs / 100);
	auto *durLabel = mlbl(QString("%1 s").arg(m.durationMs / 1000.0, 0, 'f', 1), "muted");
	connect(dur, &QSlider::valueChanged, this, [apply, durLabel](int v) {
		durLabel->setText(QString("%1 s").arg(v / 10.0, 0, 'f', 1));
		apply([&](Mode &c) { c.durationMs = v * 100; });
	});
	durRow->addWidget(dur, 1);
	durRow->addWidget(durLabel);
	form->addRow(mlbl(T("Durée"), "formLabel"), durRow);

	auto *screens = new QComboBox;
	for (const char *id : {"un", "deux", "multi"})
		screens->addItem(Modes::screensLabel(id), id);
	screens->setCurrentIndex(std::max(0, screens->findData(m.screens)));
	connect(screens, &QComboBox::currentIndexChanged, this,
		[apply, screens](int) { apply([&](Mode &c) { c.screens = screens->currentData().toString(); }); });
	form->addRow(mlbl(T("Écrans"), "formLabel"), screens);

	auto *quality = new QComboBox;
	const QVector<QPair<QString, int>> q = {{T("Économe · 3 Mb/s"), 3000},
						 {T("Standard · 6 Mb/s"), 6000},
						 {T("Haute · 9 Mb/s"), 9000},
						 {T("Très haute · 15 Mb/s"), 15000}};
	for (const auto &p : q)
		quality->addItem(p.first, p.second);
	quality->setCurrentIndex(std::max(0, quality->findData(m.videoKbps)));
	connect(quality, &QComboBox::currentIndexChanged, this,
		[apply, quality](int) { apply([&](Mode &c) { c.videoKbps = quality->currentData().toInt(); }); });
	form->addRow(mlbl(T("Qualité du direct"), "formLabel"), quality);

	auto *logo = new QCheckBox(T("Logo StudioSpace toujours à l'antenne"));
	logo->setChecked(m.logo);
	connect(logo, &QCheckBox::toggled, this, [apply](bool on) { apply([&](Mode &c) { c.logo = on; }); });
	form->addRow(QString(), logo);
	auto *tag = new QCheckBox(T("Étiquette « En direct » pendant le direct"));
	tag->setChecked(m.liveTagWhenLive);
	connect(tag, &QCheckBox::toggled, this, [apply](bool on) { apply([&](Mode &c) { c.liveTagWhenLive = on; }); });
	form->addRow(QString(), tag);

	auto *dirRow = new QHBoxLayout;
	auto *dir = new QComboBox;
	for (const char *id : {"manuel", "calme", "normal", "vif"})
		dir->addItem(Modes::directorLabel(id), id);
	dir->setCurrentIndex(std::max(0, dir->findData(m.director)));
	connect(dir, &QComboBox::currentIndexChanged, this,
		[apply, dir](int) { apply([&](Mode &c) { c.director = dir->currentData().toString(); }); });
	auto *cut = new QComboBox;
	cut->addItem(T("Sans plan de coupe"), 0);
	for (int sec : {15, 25, 40, 60})
		cut->addItem(QString(T("Plan de coupe toutes les %1 s")).arg(sec), sec);
	cut->setCurrentIndex(std::max(0, cut->findData(m.cutawayS)));
	cut->setToolTip(T("Quand une personne parle longtemps, un court plan large, puis retour sur elle."));
	connect(cut, &QComboBox::currentIndexChanged, this,
		[apply, cut](int) { apply([&](Mode &c) { c.cutawayS = cut->currentData().toInt(); }); });
	dirRow->addWidget(dir, 1);
	dirRow->addWidget(cut, 1);
	form->addRow(mlbl(T("Réalisation"), "formLabel"), dirRow);
	auto *follow = new QComboBox;
	follow->addItem(Modes::followLabel("garder"), QStringList{"garder", "-1"});
	follow->addItem(Modes::followLabel("non"), QStringList{"non", "-1"});
	follow->addItem(Modes::followLabel("visages"), QStringList{"visages", "-1"});
	for (int f = 0; f < 3; ++f)
		follow->addItem(Modes::followLabel("personne") + " · " + SubjectTracker::framingLabel(f),
				QStringList{"personne", QString::number(f)});
	for (int k = 0; k < follow->count(); ++k) {
		const QStringList d = follow->itemData(k).toStringList();
		if (d[0] == m.follow && (d[0] != "personne" || d[1].toInt() == m.followFraming))
			follow->setCurrentIndex(k);
	}
	follow->setToolTip(T("Quand on choisit ce mode : les plans serrés suivent les visages, ou les plans « Suivi » suivent la personne choisie."));
	connect(follow, &QComboBox::currentIndexChanged, this, [apply, follow](int) {
		const QStringList d = follow->currentData().toStringList();
		apply([&](Mode &c) {
			c.follow = d[0];
			c.followFraming = d[1].toInt();
		});
	});
	form->addRow(mlbl(T("Suivi"), "formLabel"), follow);
	auto *subs = new QCheckBox(T("Sous-titres automatiques (à l'antenne et sur les plateformes)"));
	subs->setChecked(m.subtitles);
	connect(subs, &QCheckBox::toggled, this, [apply](bool on) { apply([&](Mode &c) { c.subtitles = on; }); });
	form->addRow(mlbl(T("Intelligence"), "formLabel"), subs);
	auto *rec = new QCheckBox(T("Enregistrer en même temps que le direct"));
	rec->setChecked(m.autoRecord);
	connect(rec, &QCheckBox::toggled, this, [apply](bool on) { apply([&](Mode &c) { c.autoRecord = on; }); });
	form->addRow(QString(), rec);

	auto *quickRow = new QGridLayout;
	quickRow->setSpacing(6);
	for (int k = 0; k <= int(GraphicKind::Image); ++k) {
		const QString id = Habillage::kindId(GraphicKind(k));
		auto *cb = new QCheckBox(Habillage::kindLabel(GraphicKind(k)));
		cb->setChecked(m.quick.contains(id));
		connect(cb, &QCheckBox::toggled, this, [apply, id](bool on) {
			apply([&](Mode &c) {
				c.quick.removeAll(id);
				if (on)
					c.quick << id;
			});
		});
		quickRow->addWidget(cb, k / 3, k % 3);
	}
	form->addRow(mlbl(T("Habillage en premier"), "formLabel"), quickRow);

	outer->addStretch();
	auto *actions = new QHBoxLayout;
	actions->addStretch();
	auto *act = new QPushButton(m.builtin ? T("Rétablir les réglages d'origine") : T("Supprimer ce mode"));
	act->setObjectName("remove");
	connect(act, &QPushButton::clicked, this, [this, i, builtin = m.builtin] {
		QTimer::singleShot(0, this, [this, i, builtin] {
			if (builtin)
				m_modes->reset(i);
			else
				m_modes->remove(i);
			rebuildList();
		});
	});
	actions->addWidget(act);
	outer->addLayout(actions);
}
