#include "hotkeysdialog.h"
#include "core/appsettings.h"
#include "i18n.h"
#include "theme.h"
#include "core/globalhotkeys.h"
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

namespace hotkeys {

const QVector<Action> &actions()
{
	static QVector<Action> list;
	if (list.isEmpty()) {
		const auto ca = Qt::CTRL | Qt::ALT;
		list << Action{0, T("Couper"), QKeySequence(ca | Qt::Key_Space)}
		     << Action{1, T("Transition auto"), QKeySequence(ca | Qt::Key_Return)};
		for (int i = 1; i <= 8; ++i)
			list << Action{1 + i, QString(T("Plan %1 en aperçu")).arg(i), QKeySequence(ca | Qt::Key(Qt::Key_0 + i))};
		list << Action{10, T("Maintenir le plan Suivi / reprendre"), QKeySequence(ca | Qt::Key_H)}
		     << Action{11, T("Suivi d'une personne : oui / non"), QKeySequence(ca | Qt::Key_F)}
		     << Action{12, T("Réalisateur auto : oui / non"), QKeySequence(ca | Qt::Key_A)}
		     << Action{13, T("Moment fort"), QKeySequence(ca | Qt::Key_M)}
		     << Action{14, T("Enregistrer / arrêter"), QKeySequence(ca | Qt::Key_R)};
	}
	return list;
}

bool enabled()
{
	return appsettings::get("raccourcis/actifs", false).toBool();
}

void setEnabled(bool on)
{
	appsettings::set("raccourcis/actifs", on);
}

QKeySequence sequence(int id)
{
	for (const Action &a : actions())
		if (a.id == id)
			return QKeySequence(appsettings::get(QString("raccourcis/%1").arg(id), a.fallback.toString()).toString());
	return {};
}

void setSequence(int id, const QKeySequence &seq)
{
	appsettings::set(QString("raccourcis/%1").arg(id), seq.toString());
}

QVector<int> apply()
{
	auto *g = GlobalHotkeys::instance();
	g->clearAll();
	QVector<int> refused;
	if (!enabled())
		return refused;
	for (const Action &a : actions())
		if (!g->set(a.id, sequence(a.id)))
			refused << a.id;
	return refused;
}

} // namespace hotkeys

static QLabel *hlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

HotkeysDialog::HotkeysDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle(T("Raccourcis globaux"));
	setStyleSheet(theme::styleSheet() + QString(R"(
QDialog { background: %1; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QKeySequenceEdit QLineEdit { background: %2; color: white; border: 1px solid rgba(255,255,255,0.28); border-radius: 10px; padding: 5px 10px; }
QCheckBox { color: white; spacing: 8px; font-weight: 700; }
QLabel#ok { color: #39D98A; }
QLabel#ko { color: #FF5A6E; }
)").arg(theme::Night.name(), theme::NightLight.name()));
	resize(640, 700);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(22, 20, 22, 18);
	v->setSpacing(12);
	v->addWidget(hlbl(T("Raccourcis <b>globaux</b>"), "h1"));
	v->addWidget(hlbl(T("Ces touches pilotent la régie même quand une autre fenêtre est devant "
			    "(navigateur, logiciel de chants, appel vidéo). Cliquez dans une case puis tapez la combinaison."),
			  "muted"));
	m_on = new QCheckBox(T("Actifs même quand StudioSpace est derrière une autre fenêtre"));
	m_on->setChecked(hotkeys::enabled());
	v->addWidget(m_on);
	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(12);
	grid->setVerticalSpacing(8);
	int row = 0;
	for (const hotkeys::Action &a : hotkeys::actions()) {
		grid->addWidget(new QLabel(a.label), row, 0);
		auto *e = new QKeySequenceEdit(hotkeys::sequence(a.id));
		e->setMinimumWidth(170);
		grid->addWidget(e, row, 1);
		auto *st = new QLabel;
		grid->addWidget(st, row, 2);
		const int id = a.id;
		connect(e, &QKeySequenceEdit::editingFinished, this, [this, e, id] {
			// One combination only (the first one typed).
			const QKeySequence s = e->keySequence().isEmpty() ? QKeySequence() : QKeySequence(e->keySequence()[0]);
			if (s != e->keySequence())
				e->setKeySequence(s);
			hotkeys::setSequence(id, s);
			refresh();
		});
		m_edits << e;
		m_states << st;
		++row;
	}
	v->addLayout(grid);
	v->addStretch();
	auto *bottom = new QHBoxLayout;
	auto *reset = new QPushButton(T("Touches par défaut"));
	reset->setObjectName("pill");
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	bottom->addWidget(reset);
	bottom->addStretch();
	bottom->addWidget(close);
	v->addLayout(bottom);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(reset, &QPushButton::clicked, this, [this] {
		const auto &list = hotkeys::actions();
		for (int i = 0; i < list.size(); ++i) {
			hotkeys::setSequence(list[i].id, list[i].fallback);
			m_edits[i]->setKeySequence(list[i].fallback);
		}
		refresh();
	});
	connect(m_on, &QCheckBox::toggled, this, [this](bool on) {
		hotkeys::setEnabled(on);
		refresh();
	});
	refresh();
}

void HotkeysDialog::refresh()
{
	const QVector<int> refused = hotkeys::apply();
	const bool on = hotkeys::enabled();
	const auto &list = hotkeys::actions();
	for (int i = 0; i < list.size(); ++i) {
		QLabel *st = m_states[i];
		const bool empty = hotkeys::sequence(list[i].id).isEmpty();
		if (!on || empty) {
			st->setText(empty ? T("aucune") : QString());
			st->setObjectName("muted");
		} else if (refused.contains(list[i].id)) {
			st->setText(T("prise par un autre logiciel"));
			st->setObjectName("ko");
		} else {
			st->setText(T("✓ prête"));
			st->setObjectName("ok");
		}
		st->style()->unpolish(st);
		st->style()->polish(st);
	}
}
