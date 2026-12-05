#include "shotbar.h"
#include "core/studio.h"
#include "sourcedisplay.h"
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

ShotTile::ShotTile(Studio *studio, int index, QWidget *parent) : QFrame(parent), m_index(index)
{
	setObjectName("tile");
	setCursor(Qt::PointingHandCursor);
	setMinimumWidth(150);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(4, 4, 4, 6);
	v->setSpacing(4);
	m_display = new SourceDisplay;
	m_display->setSource(studio->shotSource(index));
	m_display->setMinimumHeight(84);
	v->addWidget(m_display, 1);

	const Shot &s = studio->shots()[index];
	auto *row = new QHBoxLayout;
	row->setContentsMargins(6, 0, 4, 0);
	auto *texts = new QVBoxLayout;
	texts->setSpacing(0);
	auto *name = new QLabel(s.name);
	name->setStyleSheet("font-weight:700; font-size:13px;");
	auto *sub = new QLabel(s.subtitle);
	sub->setObjectName("muted");
	texts->addWidget(name);
	texts->addWidget(sub);
	row->addLayout(texts, 1);
	auto *num = new QLabel(QString::number(index + 1));
	num->setObjectName("tileNumber");
	row->addWidget(num, 0, Qt::AlignTop);
	v->addLayout(row);
}

void ShotTile::setState(const QString &state)
{
	setProperty("state", state);
	style()->unpolish(this);
	style()->polish(this);
}

void ShotTile::mousePressEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton)
		emit clicked(m_index);
}

void ShotTile::mouseDoubleClickEvent(QMouseEvent *e)
{
	if (e->button() == Qt::LeftButton)
		emit doubleClicked(m_index);
}

ShotBar::ShotBar(Studio *studio, QWidget *parent) : QFrame(parent), m_studio(studio)
{
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(8);
	m_tabs = new QHBoxLayout;
	m_tabs->setSpacing(8);
	v->addLayout(m_tabs);
	m_tiles = new QHBoxLayout;
	m_tiles->setSpacing(10);
	v->addLayout(m_tiles, 1);
	m_tabGroup = new QButtonGroup(this);
	m_tabGroup->setExclusive(true);

	connect(studio, &Studio::shotsChanged, this, &ShotBar::rebuild);
	connect(studio, &Studio::previewChanged, this, &ShotBar::refreshStates);
	connect(studio, &Studio::programChanged, this, &ShotBar::refreshStates);
	rebuild();
}

void ShotBar::rebuild()
{
	auto clear = [](QLayout *l) {
		while (QLayoutItem *it = l->takeAt(0)) {
			delete it->widget();
			delete it;
		}
	};
	clear(m_tabs);
	clear(m_tiles);
	m_tileWidgets.clear();

	QStringList tabs{"Tous"};
	tabs << m_studio->groups();
	for (const QString &g : tabs) {
		auto *b = new QPushButton(g);
		b->setObjectName("tab");
		b->setCheckable(true);
		b->setChecked(g == (m_group.isEmpty() ? QString("Tous") : m_group));
		b->setCursor(Qt::PointingHandCursor);
		m_tabGroup->addButton(b);
		connect(b, &QPushButton::clicked, this, [this, g] { filter(g == "Tous" ? QString() : g); });
		m_tabs->addWidget(b);
	}
	m_tabs->addStretch();
	auto *hint = new QLabel("1-9 aperçu · Espace couper · Entrée auto");
	hint->setObjectName("muted");
	m_tabs->addWidget(hint);

	for (int i = 0; i < m_studio->shots().size(); ++i) {
		auto *t = new ShotTile(m_studio, i);
		connect(t, &ShotTile::clicked, m_studio, &Studio::setPreview);
		connect(t, &ShotTile::doubleClicked, this, [this](int idx) {
			m_studio->setPreview(idx);
			m_studio->cut();
		});
		m_tiles->addWidget(t, 1);
		m_tileWidgets.push_back(t);
	}
	filter(m_group);
	refreshStates();
}

void ShotBar::filter(const QString &group)
{
	m_group = group;
	for (ShotTile *t : m_tileWidgets) {
		const Shot &s = m_studio->shots()[t->index()];
		t->setVisible(group.isEmpty() || s.group == group);
	}
}

void ShotBar::refreshStates()
{
	for (ShotTile *t : m_tileWidgets)
		t->setState(t->index() == m_studio->program()   ? "program"
			    : t->index() == m_studio->preview() ? "preview"
								 : "");
}
