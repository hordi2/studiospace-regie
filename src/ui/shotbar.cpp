#include "shotbar.h"
#include "filtersdialog.h"
#include <QTimer>
#include <obs.h>
#include "i18n.h"
#include "core/studio.h"
#include "core/camcontrol.h"
#include "sourcedisplay.h"
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QGridLayout>
#include <cmath>
#include <algorithm>
#include <QLabel>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QMenu>
#include "sourcetunedialog.h"
#include "cameraformatdialog.h"
#include "phoneconnect.h"
#include <QPushButton>
#include <QLineEdit>
#include <QStyle>
#include <QVBoxLayout>
#include <memory>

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
	m_single = s.layout.kind == "single" && s.input;
	m_camera = m_single && CameraFormatDialog::offers(s.input);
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
	// A receiver (OBS, vMix, encoder): says whether the picture arrives.
	if (s.input && QString(obs_source_get_id(s.input)) == "ffmpeg_source") {
		obs_data_t *d = obs_source_get_settings(s.input);
		const QString in = QString::fromUtf8(obs_data_get_string(d, "input"));
		const bool receiver = QString::fromUtf8(obs_data_get_string(d, "ffmpeg_options")).contains("listen=1") ||
				      in.contains("mode=listener");
		obs_data_release(d);
		if (receiver) {
			// Weak: the source can go away before the tile is rebuilt.
			std::shared_ptr<obs_weak_source_t> weak(obs_source_get_weak_source(s.input), obs_weak_source_release);
			const QString base = s.subtitle;
			auto *timer = new QTimer(this);
			const auto update = [sub, weak, base] {
				obs_source_t *src = obs_weak_source_get_source(weak.get());
				const uint32_t w = src ? obs_source_get_width(src) : 0, h = src ? obs_source_get_height(src) : 0;
				obs_source_release(src);
				if (w && h) {
					sub->setText(QString("<span style='color:#22C55E'>●</span> %1 · %2×%3").arg(base).arg(w).arg(h));
					sub->setToolTip(T("L'image arrive."));
				} else {
					sub->setText(QString("<span style='color:#FFB020'>●</span> %1").arg(T("En attente du signal")));
					sub->setToolTip(T("Lancez la diffusion dans OBS, vMix ou l'encodeur (bouton « Démarrer le streaming »)."));
				}
			};
			connect(timer, &QTimer::timeout, sub, update);
			update();
			timer->start(1000);
		}
	}
	row->addLayout(texts, 1);
	// A driven camera (Blackmagic, Canon, Sony): REC on its card, card time left, battery.
	if (m_single) {
		std::shared_ptr<obs_weak_source_t> weak(obs_source_get_weak_source(s.input), obs_weak_source_release);
		m_weak = weak;
		m_camBadge = new QLabel;
		m_camBadge->setObjectName("camBadge");
		m_camBadge->hide();
		row->addWidget(m_camBadge, 0, Qt::AlignTop);
		// An iPhone camera: "en attente" + a link to connect it (core/phonecam.h).
		m_camBadge->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
		connect(m_camBadge, &QLabel::linkActivated, this, [this, weak](const QString &link) {
			obs_source_t *src = obs_weak_source_get_source(weak.get());
			if (src) {
				if (link == "connect")
					connectPhone(this, src);
				else
					releasePhone(src);
				refreshCamera(src);
			}
			obs_source_release(src);
		});
		auto *timer = new QTimer(this);
		const auto check = [this, weak] {
			obs_source_t *src = obs_weak_source_get_source(weak.get());
			if (src)
				refreshCamera(src);
			else
				m_camBadge->hide();
			obs_source_release(src);
		};
		connect(timer, &QTimer::timeout, this, check);
		timer->start(1000);
		check();
	}
	m_badge = new QLabel;
	m_badge->hide();
	row->addWidget(m_badge, 0, Qt::AlignTop);
	auto *num = new QLabel(QString::number(index + 1));
	num->setObjectName("tileNumber");
	row->addWidget(num, 0, Qt::AlignTop);
	v->addLayout(row);
}

void ShotTile::refreshCamera(obs_source_t *src)
{
	if (phonecam::isPhone(src)) {
		const bool parked = phonecam::isParked(src);
		const QString text = parked ? QStringLiteral("<span style='color:#FFB020'>●</span> %1 · <a href='connect' style='color:#1A5BFF'>%2</a>")
						     .arg(T("iPhone en attente"), T("Connecter"))
					   : QStringLiteral("<span style='color:#22C55E'>●</span> %1").arg(T("iPhone connecté"));
		if (m_camBadge->text() != text)
			m_camBadge->setText(text);
		m_camBadge->setToolTip(parked ? T("L'iPhone ne sert de caméra que quand vous cliquez sur « Connecter ».")
					      : T("Clic droit › « Libérer l'iPhone » pour le rendre. S'il s'éloigne, il est libéré tout seul."));
		m_camBadge->show();
		return;
	}
	if (camcontrol::address(src).brand.isEmpty()) {
		m_camBadge->hide();
		return;
	}
	CameraLink *cam = camcontrol::link(src);
	if (!cam) {
		m_camBadge->hide();
		return;
	}
	const CamState &st = cam->state();
	QStringList parts;
	if (!st.online) {
		parts << QStringLiteral("<span style='color:#FFB020'>●</span> %1").arg(T("hors ligne"));
	} else {
		if (st.recording)
			parts << QStringLiteral("<span style='color:#FF3B3B;font-weight:800'>● REC</span>");
		if (st.remainingS >= 0) {
			const QString c = st.remainingS < 600 ? "#FFB020" : "inherit";
			parts << QStringLiteral("<span style='color:%1'>▭ %2</span>").arg(c, camcontrol::remaining(st.remainingS));
		}
		if (st.batteryPct >= 0) {
			const QString c = st.batteryPct < 20 ? "#FF3B3B" : "inherit";
			parts << QStringLiteral("<span style='color:%1'>▮ %2 %</span>").arg(c).arg(st.batteryPct);
		}
	}
	m_camBadge->setText(parts.join(QStringLiteral("  ")));
	m_camBadge->setToolTip(QString(T("%1 · %2 · ISO %3 · %4 K")).arg(CameraLink::brandLabel(cam->brand()),
								     st.product.isEmpty() ? cam->host() : st.product)
				       .arg(st.iso)
				       .arg(st.whiteBalance));
	m_camBadge->setVisible(!parts.isEmpty());
}

void ShotTile::setState(const QString &state)
{
	setProperty("state", state);
	style()->unpolish(this);
	style()->polish(this);
	m_badge->setVisible(!state.isEmpty() && !m_compact);
	m_badge->setText(state == "program" ? T("● ANTENNE") : T("APERÇU"));
	m_badge->setObjectName(state == "program" ? "programBadge" : "previewBadge");
	m_badge->style()->unpolish(m_badge);
	m_badge->style()->polish(m_badge);
}

void ShotTile::setCompact(bool on)
{
	m_compact = on;
	setMinimumWidth(on ? 100 : 150);
	m_display->setMinimumHeight(on ? 56 : 84);
	if (on)
		m_badge->hide();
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

void ShotTile::contextMenuEvent(QContextMenuEvent *e)
{
	obs_source_t *held = nullptr;
	QMenu menu(this);
	QAction *edit = menu.addAction(T("Composer la scène à la souris… (Q)"), this, [this] { emit sceneEditRequested(m_index); });
	QFont bold = edit->font();
	bold.setBold(true);
	edit->setFont(bold);
	menu.addAction(T("Transition pour arriver sur cette scène…"), this, [this] { emit sceneTransitionRequested(m_index); });
	menu.addAction(T("Filtres de la scène…"), this, [this] { emit filtersRequested(m_index, true); });
	menu.addAction(T("Dupliquer la scène"), this, [this] { emit sceneDuplicateRequested(m_index); });
	menu.addSeparator();
	if (m_single) {
		menu.addAction(T("Cadrer : zoom dans l'image…"), this, [this] { emit frameRequested(m_index); });
		menu.addAction(T("Dupliquer en nouvelle vue"), this, [this] { emit viewRequested(m_index); });
		// Held until the menu is closed: its iPhone actions use the source.
		if (m_camera && m_weak)
			held = obs_weak_source_get_source(m_weak.get());
		if (held)
			addPhoneActions(menu, this, held);
		if (m_camera)
			menu.addAction(T("Qualité de l'image : résolution, images par seconde…"), this,
				       [this] { emit formatRequested(m_index); });
		menu.addAction(T("Image : couleur, lumière, masque, fond vert…"), this, [this] { emit tuneRequested(m_index); });
		menu.addAction(T("Filtres de la source…"), this, [this] { emit filtersRequested(m_index, false); });
		menu.addSeparator();
	}
	menu.addAction(T("Renommer…"), this, [this] { emit renameRequested(m_index); });
	menu.addAction(T("Retirer de la régie"), this, [this] { emit removeRequested(m_index); });
	menu.exec(e->globalPos());
	obs_source_release(held);
}

ShotBar::ShotBar(Studio *studio, QWidget *parent) : QFrame(parent), m_studio(studio)
{
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(8);
	m_tabs = new QHBoxLayout;
	m_tabs->setSpacing(8);
	v->addLayout(m_tabs);
	m_tiles = new QGridLayout;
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
	while (QLayoutItem *it = m_tiles->takeAt(0))
		delete it; // the tiles of other pages are not in the layout: deleted here
	qDeleteAll(m_tileWidgets);
	m_tileWidgets.clear();
	delete m_add;
	m_add = nullptr;

	QStringList tabs{T("Tous")};
	tabs << m_studio->groups();
	for (const QString &g : tabs) {
		auto *b = new QPushButton(g);
		b->setObjectName("tab");
		b->setCheckable(true);
		b->setChecked(g == (m_group.isEmpty() ? T("Tous") : m_group));
		b->setCursor(Qt::PointingHandCursor);
		m_tabGroup->addButton(b);
		connect(b, &QPushButton::clicked, this, [this, g] { filter(g == T("Tous") ? QString() : g); });
		b->setVisible(m_layout != Column); // too narrow beside the programme
		m_tabs->addWidget(b);
	}
	m_tabs->addStretch();
	// More shots than the width can hold: pages, so 20 cameras never widen the window.
	m_prev = new QPushButton("◀");
	m_next = new QPushButton("▶");
	for (QPushButton *b : {m_prev, m_next}) {
		b->setObjectName("pill");
		b->setCursor(Qt::PointingHandCursor);
		b->setFixedWidth(40);
	}
	m_pageLabel = new QLabel;
	m_pageLabel->setObjectName("muted");
	connect(m_prev, &QPushButton::clicked, this, [this] { --m_page; filter(m_group); });
	connect(m_next, &QPushButton::clicked, this, [this] { ++m_page; filter(m_group); });
	m_tabs->addWidget(m_prev);
	m_tabs->addWidget(m_pageLabel);
	m_tabs->addWidget(m_next);
	m_tabs->addSpacing(12);
	// Grille: « + » is a button here, not a big empty tile among the cameras.
	m_addPill = new QPushButton(T("+ Scène ou source"));
	m_addPill->setObjectName("pill");
	m_addPill->setCursor(Qt::PointingHandCursor);
	connect(m_addPill, &QPushButton::clicked, this, &ShotBar::addRequested);
	m_addPill->setVisible(m_layout == Grid);
	m_tabs->addWidget(m_addPill);
	m_tabs->addSpacing(8);
	auto *compose = new QPushButton(T("+ Composer un plan"));
	compose->setObjectName("pill");
	compose->setCursor(Qt::PointingHandCursor);
	compose->setToolTip(T("Duo, incrustation ou trio à partir de vos sources (touche K)"));
	connect(compose, &QPushButton::clicked, this, &ShotBar::composeRequested);
	m_tabs->addWidget(compose);
	m_tabs->addSpacing(12);
	auto *hint = new QLabel(T("1-9 aperçu · Espace couper · Entrée auto"));
	hint->setObjectName("muted");
	m_tabs->addWidget(hint);
	m_compose = compose;
	m_hint = hint;
	compose->setVisible(m_layout != Column);
	hint->setVisible(m_layout == Row);

	for (int i = 0; i < m_studio->shots().size(); ++i) {
		auto *t = new ShotTile(m_studio, i);
		connect(t, &ShotTile::clicked, m_studio, &Studio::setPreview);
		connect(t, &ShotTile::doubleClicked, this, [this](int idx) {
			m_studio->setPreview(idx);
			m_studio->cut();
		});
		connect(t, &ShotTile::renameRequested, this, [this](int idx) {
			bool ok = false;
			const QString n = QInputDialog::getText(this, T("Renommer"), T("Nom du plan"),
								QLineEdit::Normal, m_studio->shots()[idx].name, &ok);
			if (ok)
				m_studio->renameShot(idx, n);
		});
		connect(t, &ShotTile::removeRequested, this, [this](int idx) {
			// Queued: the tile that asked is destroyed by the rebuild.
			QMetaObject::invokeMethod(m_studio, [s = m_studio, idx] { s->removeShot(idx); },
						  Qt::QueuedConnection);
		});
		connect(t, &ShotTile::frameRequested, this, &ShotBar::frameRequested);
		connect(t, &ShotTile::sceneEditRequested, this, &ShotBar::sceneEditRequested);
		connect(t, &ShotTile::sceneTransitionRequested, this, &ShotBar::sceneTransitionRequested);
		connect(t, &ShotTile::sceneDuplicateRequested, this, [this](int idx) { m_studio->duplicateScene(idx); });
		connect(t, &ShotTile::filtersRequested, this, [this](int idx, bool scene) {
			if (idx < 0 || idx >= m_studio->shots().size())
				return;
			obs_source_t *src = scene ? m_studio->shotSource(idx) : m_studio->shots()[idx].input;
			if (!src)
				return;
			FiltersDialog dlg(src, window());
			dlg.exec();
		});
		connect(t, &ShotTile::tuneRequested, this, [this](int idx) {
			if (idx < 0 || idx >= m_studio->shots().size() || !m_studio->shots()[idx].input)
				return;
			SourceTuneDialog dlg(m_studio->shots()[idx].input, window());
			dlg.exec();
		});
		connect(t, &ShotTile::formatRequested, this, [this](int idx) {
			if (idx < 0 || idx >= m_studio->shots().size() || !m_studio->shots()[idx].input)
				return;
			CameraFormatDialog dlg(m_studio->shots()[idx].input, window());
			dlg.exec();
		});
		connect(t, &ShotTile::viewRequested, this, [this](int idx) {
			QMetaObject::invokeMethod(this, [this, idx] {
				const int n = m_studio->duplicateAsView(idx);
				if (n >= 0)
					emit frameRequested(n);
			}, Qt::QueuedConnection);
		});
		if (m_layout == Row)
			t->setMaximumWidth(300);
		t->setCompact(m_layout != Grid);
		m_tileWidgets.push_back(t);
	}
	auto *add = new QPushButton(T("+\nScène ou\nsource"));
	add->setObjectName("addTile");
	add->setCursor(Qt::PointingHandCursor);
	add->setMinimumWidth(m_layout == Row ? 120 : 80);
	if (m_layout == Row)
		add->setMaximumWidth(m_tileWidgets.isEmpty() ? 16777215 : 150);
	add->setMinimumHeight(m_layout == Row ? 110 : 54);
	add->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
	if (m_layout != Row)
		add->setText(T("+  Scène ou source"));
	connect(add, &QPushButton::clicked, this, &ShotBar::addRequested);
	m_add = add;
	filter(m_group);
	refreshStates();
}

void ShotBar::filter(const QString &group)
{
	if (group != m_group)
		m_page = 0;
	m_group = group;
	QVector<ShotTile *> shown;
	for (ShotTile *t : m_tileWidgets) {
		const Shot &s = m_studio->shots()[t->index()];
		if (group.isEmpty() || s.group == group)
			shown << t;
		else
			t->setVisible(false);
	}
	// "Une grande": the shot on air is the big one.
	if (m_layout == Grid && m_gridStyle == 2) {
		for (int i = 0; i < shown.size(); ++i)
			if (shown[i]->index() == m_studio->program()) {
				shown.move(i, 0);
				break;
			}
		m_bigShot = m_studio->program();
	}
	const int per = perPage();
	const int pages = std::max(1, int((shown.size() + per - 1) / per));
	m_page = std::clamp(m_page, 0, pages - 1);
	// Lay the page out: one row, one column, or a grid.
	while (QLayoutItem *it = m_tiles->takeAt(0))
		delete it;
	for (int r = 0; r < m_tiles->rowCount(); ++r)
		m_tiles->setRowStretch(r, 0);
	for (int c = 0; c < m_tiles->columnCount(); ++c)
		m_tiles->setColumnStretch(c, 0);
	QVector<QWidget *> page;
	for (int i = 0; i < shown.size(); ++i) {
		shown[i]->setVisible(i / per == m_page);
		if (i / per == m_page)
			page << shown[i];
	}
	if (m_add && m_layout != Grid && (m_page == pages - 1 || shown.isEmpty()))
		page << m_add;
	if (m_add)
		m_add->setVisible(page.contains(m_add));
	const int n = page.size();
	if (m_layout == Grid) {
		layGrid(page);
	} else {
		int cols = m_layout == Row ? std::max(n, 1) : 2;
		for (int i = 0; i < n; ++i)
			m_tiles->addWidget(page[i], i / cols, i % cols);
		const int rows = (n + cols - 1) / std::max(cols, 1);
		if (m_layout == Row) {
			for (int c = 0; c < cols; ++c)
				m_tiles->setColumnStretch(c, page.value(c) == m_add ? 0 : 1);
			m_tiles->setColumnStretch(cols, shown.isEmpty() ? 0 : 1);
		} else {
			for (int c = 0; c < cols; ++c)
				m_tiles->setColumnStretch(c, 1);
			m_tiles->setRowStretch(rows, 1);
		}
	}
	if (m_prev) {
		m_prev->setVisible(pages > 1);
		m_next->setVisible(pages > 1);
		m_pageLabel->setVisible(pages > 1);
		m_prev->setEnabled(m_page > 0);
		m_next->setEnabled(m_page < pages - 1);
		m_pageLabel->setText(QString("%1 / %2").arg(m_page + 1).arg(pages));
	}
}

// Grille: every picture exactly 16:9 (no black bars beside it), as big as
// the room allows, the whole grid centred. The caption under the picture
// (name, ANTENNE / APERÇU, key number) takes kCaption pixels.
void ShotBar::layGrid(const QVector<QWidget *> &page)
{
	constexpr int kGap = 10, kCaption = 52, kPad = 8;
	const int n = page.size();
	if (n == 0)
		return;
	const int W = std::max(200, width());
	const int H = std::max(150, height() - m_tabs->sizeHint().height() - 8);
	const auto tileH = [](int w) { return (w - kPad) * 9 / 16 + kCaption; };
	// Widest tile for this number of columns.
	const auto fit = [&](int cols, int count) {
		const int rows = (count + cols - 1) / cols;
		const int byW = (W - (cols - 1) * kGap) / cols;
		const int byH = ((H - (rows - 1) * kGap) / rows - kCaption) * 16 / 9 + kPad;
		return std::max(80, std::min(byW, byH));
	};
	int cols = 1, w = 80;
	if (m_gridStyle == 1) {
		cols = std::min(3, n);
		w = fit(cols, n);
	} else if (m_gridStyle == 2 && n > 1) {
		// One big (the shot on air) across, the others below.
		cols = n - 1 > 4 ? 3 : std::max(2, std::min(n - 1, 2));
		const int smallRows = (n - 1 + cols - 1) / cols;
		w = (W - (cols - 1) * kGap) / cols;
		while (w > 80) {
			const int bigW = cols * w + (cols - 1) * kGap;
			if (tileH(bigW) + smallRows * (tileH(w) + kGap) <= H)
				break;
			w -= 4;
		}
		const int bigW = cols * w + (cols - 1) * kGap;
		page[0]->setFixedSize(bigW, tileH(bigW));
		m_tiles->addWidget(page[0], 1, 1, 1, cols, Qt::AlignCenter);
		for (int i = 1; i < n; ++i) {
			page[i]->setFixedSize(w, tileH(w));
			m_tiles->addWidget(page[i], 2 + (i - 1) / cols, 1 + (i - 1) % cols);
		}
		m_tiles->setColumnStretch(0, 1);
		m_tiles->setColumnStretch(cols + 1, 1);
		m_tiles->setRowStretch(0, 1);
		m_tiles->setRowStretch(2 + smallRows, 1);
		return;
	} else {
		for (int c = 1; c <= n; ++c) {
			const int cw = fit(c, n);
			if (cw > w) {
				w = cw;
				cols = c;
			}
		}
	}
	const int rows = (n + cols - 1) / cols;
	for (int i = 0; i < n; ++i) {
		page[i]->setFixedSize(w, tileH(w));
		m_tiles->addWidget(page[i], 1 + i / cols, 1 + i % cols);
	}
	m_tiles->setColumnStretch(0, 1);
	m_tiles->setColumnStretch(cols + 1, 1);
	m_tiles->setRowStretch(0, 1);
	m_tiles->setRowStretch(rows + 1, 1);
}

int ShotBar::perPage() const
{
	if (m_layout == Grid)
		return m_gridStyle == 0 ? 25 : 12;
	if (m_layout == Column) {
		// Two across: 16:9 picture plus its caption, 10 px apart.
		const int tileH = int((width() - 10) / 2.0 * 9.0 / 16.0) + 46;
		return std::max(2, 2 * ((height() - 40 - 60) / (tileH + 10)));
	}
	// Tiles are 150 to 300 px wide, 10 px apart, plus the "Ajouter" tile.
	return std::max(1, (width() - 150) / 160);
}

void ShotBar::setGridStyle(int style)
{
	style = std::clamp(style, 0, 2);
	if (style == m_gridStyle)
		return;
	m_gridStyle = style;
	m_page = 0;
	filter(m_group);
}

void ShotBar::setLayoutMode(Layout l)
{
	if (l == m_layout)
		return;
	m_layout = l;
	m_page = 0;
	rebuild();
}

void ShotBar::resizeEvent(QResizeEvent *e)
{
	QFrame::resizeEvent(e);
	filter(m_group);
}

void ShotBar::refreshStates()
{
	if (m_layout == Grid && m_gridStyle == 2 && m_bigShot != m_studio->program())
		filter(m_group);
	for (ShotTile *t : m_tileWidgets)
		t->setState(t->index() == m_studio->program()   ? "program"
			    : t->index() == m_studio->preview() ? "preview"
								 : "");
}
