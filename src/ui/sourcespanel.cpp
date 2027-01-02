#include "sourcespanel.h"
#include "core/elementsource.h"
#include "core/framesource.h"
#include "core/audiomixer.h"
#include "core/sourcecatalog.h"
#include "core/studio.h"
#include "elementdialog.h"
#include "filtersdialog.h"
#include "i18n.h"
#include "sceneeditor.h"
#include "sourceicon.h"
#include "sourcetunedialog.h"
#include <QCursor>
#include "cameraformatdialog.h"
#include "phoneconnect.h"
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>

namespace {
const char *kStyle = R"(
SourcesPanel QListWidget { background: transparent; border: none; outline: none; }
SourcesPanel QListWidget::item { border-radius: 10px; margin: 1px 0; }
SourcesPanel QListWidget::item:selected { background: rgba(26, 91, 255, 0.28); }
SourcesPanel QListWidget::item:hover:!selected { background: rgba(255, 255, 255, 0.06); }
QPushButton#srcTool { background: rgba(255,255,255,0.07); border: 1px solid rgba(255,255,255,0.10);
  border-radius: 9px; color: white; font-size: 14px; font-weight: 700; min-width: 30px; min-height: 28px; padding: 0 6px; }
QPushButton#srcTool:hover { background: rgba(255,255,255,0.14); }
QPushButton#srcTool:checked { background: #1A5BFF; border-color: #1A5BFF; }
QPushButton#srcTool:disabled { color: rgba(255,255,255,0.25); }
QPushButton#srcAdd { background: #1A5BFF; border: none; border-radius: 9px; color: white; font-weight: 800;
  min-height: 28px; padding: 0 12px; }
QPushButton#srcAdd:hover { background: #3A72FF; }
QPushButton#rowEye, QPushButton#rowLock, QPushButton#rowSound { background: transparent; border: none; color: white; font-size: 14px;
  min-width: 24px; max-width: 24px; min-height: 24px; }
QPushButton#rowEye:hover, QPushButton#rowLock:hover, QPushButton#rowSound:hover { background: rgba(255,255,255,0.10); border-radius: 6px; }
QLabel#srcState { border-radius: 8px; padding: 2px 8px; font-size: 10px; font-weight: 800; letter-spacing: 1px; }
QLabel#srcState[air="true"] { background: #FF3D57; color: white; }
QLabel#srcState[air="false"] { background: #22C55E; color: #04170B; }
)";

QPushButton *tool(const QString &text, const QString &tip)
{
	auto *b = new QPushButton(text);
	b->setObjectName("srcTool");
	b->setToolTip(tip);
	b->setCursor(Qt::PointingHandCursor);
	return b;
}
} // namespace

SourcesPanel::SourcesPanel(Studio *studio, QWidget *parent) : QFrame(parent), m_studio(studio)
{
	setObjectName("panel");
	setStyleSheet(kStyle);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(12, 10, 12, 10);
	v->setSpacing(8);

	auto *head = new QHBoxLayout;
	head->setSpacing(6);
	auto *eyebrow = new QLabel(T("SOURCES DE LA SCÈNE"));
	eyebrow->setObjectName("eyebrow");
	head->addWidget(eyebrow);
	head->addStretch();
	m_state = new QLabel;
	m_state->setObjectName("srcState");
	head->addWidget(m_state);
	v->addLayout(head);
	m_title = new QLabel;
	m_title->setStyleSheet("font-weight:800; font-size:15px;");
	m_title->setToolTip(T("Cliquez sur une scène : ses sources s'affichent ici."));
	v->addWidget(m_title);

	m_list = new QListWidget;
	m_list->setDragDropMode(QAbstractItemView::InternalMove);
	m_list->setDefaultDropAction(Qt::MoveAction);
	m_list->setSelectionMode(QAbstractItemView::SingleSelection);
	m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	m_list->setContextMenuPolicy(Qt::CustomContextMenu);
	m_list->setToolTip(T("Glissez une source plus haut pour la mettre devant, plus bas pour la mettre derrière."));
	v->addWidget(m_list, 1);
	m_empty = new QLabel(T("Aucune source dans cette scène.\nAjoutez une caméra, une photo, une vidéo, un texte… avec ＋."));
	m_empty->setObjectName("muted");
	m_empty->setWordWrap(true);
	m_empty->setAlignment(Qt::AlignCenter);
	v->addWidget(m_empty, 1);

	auto *tools = new QHBoxLayout;
	tools->setSpacing(5);
	m_add = new QPushButton(T("+  Ajouter une source"));
	m_add->setObjectName("srcAdd");
	m_add->setCursor(Qt::PointingHandCursor);
	m_add->setToolTip(T("Nouvelle source de n'importe quel type, ou une source déjà créée"));
	m_remove = tool(QStringLiteral("－"), T("Retirer de la scène (la source reste dans la bibliothèque)"));
	m_up = tool(QStringLiteral("▲"), T("Monter : devant les autres"));
	m_down = tool(QStringLiteral("▼"), T("Descendre : derrière les autres"));
	m_place = tool(QStringLiteral("✥"), T("Déplacer et agrandir les sources à la souris, directement sur l'image"));
	m_place->setCheckable(true);
	m_more = tool(QStringLiteral("⋯"), T("Filtres, réglages, plein écran, renommer…"));
	v->addWidget(m_add);
	for (QPushButton *b : {m_up, m_down, m_remove, m_place, m_more})
		tools->addWidget(b, 1);
	v->addLayout(tools);

	connect(m_add, &QPushButton::clicked, this, &SourcesPanel::addMenu);
	connect(m_remove, &QPushButton::clicked, this, &SourcesPanel::removeCurrent);
	connect(m_up, &QPushButton::clicked, this, [this] { moveCurrent(1); });
	connect(m_down, &QPushButton::clicked, this, [this] { moveCurrent(2); });
	connect(m_place, &QPushButton::toggled, this, [this](bool on) {
		if (!m_sync)
			emit placingWanted(on);
	});
	connect(m_more, &QPushButton::clicked, this, [this] {
		itemMenu(current(), m_more->mapToGlobal(QPoint(0, m_more->height())));
	});
	connect(m_list, &QListWidget::currentRowChanged, this, [this] {
		const bool any = current() != nullptr;
		for (QPushButton *b : {m_remove, m_up, m_down})
			b->setEnabled(any);
		if (!m_sync)
			emit itemSelected(current());
	});
	connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &p) {
		QListWidgetItem *li = m_list->itemAt(p);
		if (li)
			m_list->setCurrentItem(li);
		itemMenu(li ? current() : nullptr, m_list->viewport()->mapToGlobal(p));
	});
	connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { emit placingWanted(true); });
	// Dragged in the list: the scene takes the new order once the drop is done.
	connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, [this] {
		if (!m_sync)
			QTimer::singleShot(0, this, &SourcesPanel::applyListOrder);
	});

	// Space, Entrée, 1-9 stay the régie's keys (couper, auto, aperçu) even after a click here.
	m_list->setFocusPolicy(Qt::NoFocus);
	for (QPushButton *b : findChildren<QPushButton *>())
		b->setFocusPolicy(Qt::NoFocus);

	// The list is rebuilt once after a burst of changes (one edit sends
	// several signals), never in the middle of another action of the panel.
	connect(studio, &Studio::previewChanged, this, [this](int i) { setShot(i); });
	connect(studio, &Studio::programChanged, this, &SourcesPanel::refreshSoon);
	connect(studio, &Studio::shotsChanged, this, [this] { setShot(m_studio->preview()); });
	connect(studio, &Studio::sceneChanged, this, [this](int s) {
		if (s == m_shot)
			refreshSoon();
	});
	connect(studio, &Studio::layoutChanged, this, &SourcesPanel::refreshSoon);
	setShot(studio->preview());
}

QVector<obs_sceneitem_t *> SourcesPanel::items() const
{
	QVector<obs_sceneitem_t *> list;
	obs_source_t *src = m_studio->shotSource(m_shot);
	obs_scene_t *scene = src ? obs_scene_from_source(src) : nullptr;
	if (scene)
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *it, void *p) {
				static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(it);
				return true;
			},
			&list);
	return list;
}

obs_sceneitem_t *SourcesPanel::current() const
{
	QListWidgetItem *li = m_list->currentItem();
	if (!li)
		return nullptr;
	auto *it = static_cast<obs_sceneitem_t *>(li->data(Qt::UserRole).value<void *>());
	return items().contains(it) ? it : nullptr;
}

void SourcesPanel::setShot(int shot)
{
	if (shot < 0 || shot >= m_studio->shots().size())
		shot = -1;
	m_shot = shot;
	refresh();
}

void SourcesPanel::setPlacing(bool on)
{
	m_sync = true;
	m_place->setChecked(on);
	m_sync = false;
}

void SourcesPanel::refreshSoon()
{
	if (m_refreshPending)
		return;
	m_refreshPending = true;
	QTimer::singleShot(0, this, [this] {
		m_refreshPending = false;
		refresh();
	});
}

void SourcesPanel::refresh()
{
	if (m_shot >= m_studio->shots().size())
		m_shot = -1;
	obs_sceneitem_t *keep = current();
	m_sync = true;
	m_list->clear();
	if (m_shot < 0) {
		m_title->setText(T("Aucune scène choisie"));
		m_state->hide();
	} else {
		m_title->setText(QString("%1  ·  %2").arg(m_shot + 1).arg(m_studio->shots()[m_shot].name));
		const bool air = m_shot == m_studio->program();
		m_state->setText(air ? T("À L'ANTENNE") : T("APERÇU"));
		m_state->setToolTip(air ? T("Cette scène est à l'antenne : vos changements se voient en direct.") : QString());
		m_state->setProperty("air", air);
		m_state->style()->unpolish(m_state);
		m_state->style()->polish(m_state);
		m_state->show();
	}
	const QVector<obs_sceneitem_t *> list = items();
	for (int i = int(list.size()) - 1; i >= 0; --i) {
		obs_sceneitem_t *it = list[i];
		obs_source_t *src = obs_sceneitem_get_source(it);
		obs_source_t *child = frame::childOf(src);
		QString glyph;
		const QString kind = sourceKind(child, &glyph);
		const bool shown = obs_sceneitem_visible(it), locked = obs_sceneitem_locked(it);

		auto *li = new QListWidgetItem;
		li->setData(Qt::UserRole, QVariant::fromValue<void *>(it));
		li->setSizeHint(QSize(10, 44));
		m_list->addItem(li);

		auto *row = new QWidget;
		row->setAttribute(Qt::WA_TransparentForMouseEvents, false);
		auto *h = new QHBoxLayout(row);
		h->setContentsMargins(8, 2, 4, 2);
		h->setSpacing(8);
		auto *g = new QLabel;
		g->setPixmap(srcicon::pixmap(child, 28, devicePixelRatioF()));
		g->setFixedSize(28, 28);
		g->setToolTip(kind);
		g->setEnabled(shown); // a hidden source's icon is greyed
		auto *texts = new QVBoxLayout;
		texts->setSpacing(0);
		auto *name = new QLabel(QString::fromUtf8(obs_source_get_name(child)));
		name->setStyleSheet(QString("font-weight:700; font-size:13px; color:%1;").arg(shown ? "white" : "rgba(255,255,255,0.4)"));
		QString sub = kind;
		if (frame::isFrame(src))
			sub += T(" · cadre");
		const int used = m_studio->scenesUsing(child);
		if (used > 1)
			sub += QString(T(" · dans %1 scènes")).arg(used);
		auto *k = new QLabel(sub);
		k->setObjectName("muted");
		k->setStyleSheet("font-size:11px;");
		texts->addWidget(name);
		texts->addWidget(k);
		auto *eye = new QPushButton(shown ? QStringLiteral("👁") : QStringLiteral("◌"));
		eye->setObjectName("rowEye");
		eye->setCursor(Qt::PointingHandCursor);
		eye->setToolTip(shown ? T("Visible : cliquez pour cacher") : T("Cachée : cliquez pour afficher"));
		auto *lock = new QPushButton(locked ? QStringLiteral("🔒") : QStringLiteral("🔓"));
		lock->setObjectName("rowLock");
		lock->setCursor(Qt::PointingHandCursor);
		lock->setToolTip(locked ? T("Verrouillée : ne bouge plus à la souris. Cliquez pour déverrouiller")
					: T("Cliquez pour verrouiller (plus de déplacement par erreur)"));
		if (!locked)
			lock->setStyleSheet("color: rgba(255,255,255,0.35);");
		eye->setFocusPolicy(Qt::NoFocus);
		lock->setFocusPolicy(Qt::NoFocus);
		// Queued: the action rebuilds the list, which deletes this very button;
		// it must not be deleted while it is still handling its own click.
		connect(eye, &QPushButton::clicked, this, [this, it] { toggleVisible(it); }, Qt::QueuedConnection);
		connect(lock, &QPushButton::clicked, this, [this, it] { toggleLocked(it); }, Qt::QueuedConnection);
		h->addWidget(g);
		h->addLayout(texts, 1);
		// A camera: its sound, to turn on or off (off by default).
		const QString ik = srcicon::key(child);
		if (AudioMixer *mx = AudioMixer::instance(); mx && (ik == "camera" || ik == "ipcam" || ik == "ndi" || ik == "phone")) {
			const bool on = mx->cameraSoundOn(child);
			auto *snd = new QPushButton(on ? QStringLiteral("🔊") : QStringLiteral("🔇"));
			snd->setObjectName("rowSound");
			snd->setCursor(Qt::PointingHandCursor);
			snd->setFocusPolicy(Qt::NoFocus);
			snd->setToolTip(on ? T("Son de la caméra allumé : cliquez pour l'éteindre")
					   : T("Son de la caméra éteint : cliquez pour l'allumer"));
			if (!on)
				snd->setStyleSheet("color: rgba(255,255,255,0.35);");
			// The camera is kept by a weak reference until the click is handled.
			std::shared_ptr<obs_weak_source_t> weak(obs_source_get_weak_source(child), obs_weak_source_release);
			connect(
				snd, &QPushButton::clicked, this,
				[this, weak] {
					obs_source_t *cam = obs_weak_source_get_source(weak.get());
					if (cam)
						toggleSound(cam);
					obs_source_release(cam);
				},
				Qt::QueuedConnection);
			h->addWidget(snd);
		}
		h->addWidget(eye);
		h->addWidget(lock);
		m_list->setItemWidget(li, row);
		if (it == keep)
			m_list->setCurrentItem(li);
	}
	m_list->setVisible(!list.isEmpty());
	m_empty->setVisible(list.isEmpty());
	const bool any = current() != nullptr;
	for (QPushButton *b : {m_remove, m_up, m_down})
		b->setEnabled(any);
	m_add->setEnabled(m_shot >= 0);
	m_place->setEnabled(m_shot >= 0);
	m_sync = false;
}

void SourcesPanel::selectItem(obs_sceneitem_t *item)
{
	m_sync = true;
	m_list->setCurrentRow(-1);
	for (int r = 0; r < m_list->count(); ++r)
		if (m_list->item(r)->data(Qt::UserRole).value<void *>() == item)
			m_list->setCurrentRow(r);
	const bool any = current() != nullptr;
	for (QPushButton *b : {m_remove, m_up, m_down})
		b->setEnabled(any);
	m_sync = false;
}

QStringList SourcesPanel::rows() const
{
	QStringList out;
	const QVector<obs_sceneitem_t *> list = items();
	for (int i = int(list.size()) - 1; i >= 0; --i) {
		QString r = QString::fromUtf8(obs_source_get_name(frame::childOf(obs_sceneitem_get_source(list[i]))));
		if (!obs_sceneitem_visible(list[i]))
			r += " caché";
		if (obs_sceneitem_locked(list[i]))
			r += " verrouillé";
		out << r;
	}
	return out;
}

void SourcesPanel::edited()
{
	if (m_shot >= 0)
		m_studio->sceneEdited(m_shot); // saved, tiles refreshed, list rebuilt (sceneChanged)
	refresh();
}

void SourcesPanel::moveCurrent(int how)
{
	obs_sceneitem_t *it = current();
	if (!it)
		return;
	// The elements of a ready-made scene (duo, trio) are placed by the régie: make it free first.
	m_studio->makeFree(m_shot);
	static const obs_order_movement moves[] = {OBS_ORDER_MOVE_TOP, OBS_ORDER_MOVE_UP, OBS_ORDER_MOVE_DOWN,
						   OBS_ORDER_MOVE_BOTTOM};
	obs_sceneitem_set_order(it, moves[std::clamp(how, 0, 3)]);
	edited();
}

void SourcesPanel::applyListOrder()
{
	// List: front first. libobs: position 0 = back.
	QVector<obs_sceneitem_t *> wanted;
	for (int r = m_list->count() - 1; r >= 0; --r)
		wanted << static_cast<obs_sceneitem_t *>(m_list->item(r)->data(Qt::UserRole).value<void *>());
	const QVector<obs_sceneitem_t *> now = items();
	if (wanted.size() != now.size() || wanted == now) {
		refresh();
		return;
	}
	m_studio->makeFree(m_shot);
	for (int pos = 0; pos < wanted.size(); ++pos)
		if (now.contains(wanted[pos]))
			obs_sceneitem_set_order_position(wanted[pos], pos);
	edited();
}

void SourcesPanel::toggleVisible(obs_sceneitem_t *item)
{
	if (!items().contains(item))
		return;
	obs_sceneitem_set_visible(item, !obs_sceneitem_visible(item));
	edited();
}

void SourcesPanel::toggleLocked(obs_sceneitem_t *item)
{
	if (!items().contains(item))
		return;
	obs_sceneitem_set_locked(item, !obs_sceneitem_locked(item));
	edited();
}

void SourcesPanel::toggleSound(obs_source_t *camera)
{
	AudioMixer *mx = AudioMixer::instance();
	if (!mx || !camera)
		return;
	const bool on = !mx->cameraSoundOn(camera);
	// Network cameras (NDI, IP) bring their sound in the stream itself.
	const bool network = srcicon::key(camera) != "camera"; // phone, NDI, IP: in the stream
	if (!on || network || mx->cameraMic(camera) || !AudioMixer::matchingMic(camera).isEmpty()) {
		mx->setCameraSound(camera, on);
		refresh();
		return;
	}
	// No microphone with the camera's name: say which one is the camera's.
	QMenu menu(this);
	auto *head = menu.addAction(T("Quel micro est celui de la caméra ?"));
	head->setEnabled(false);
	if (obs_source_get_output_flags(camera) & OBS_SOURCE_AUDIO)
		menu.addAction(T("Le son qui arrive avec l'image (HDMI, carte de capture)"), this, [this, mx, camera] {
			mx->setCameraSound(camera, true);
			refresh();
		});
	menu.addSeparator();
	for (const SourceDevice &d : catalog::devices(catalog::micCategory())) {
		if (d.value.isEmpty() || d.value == "default")
			continue;
		menu.addAction(srcicon::icon("mic"), d.name, this, [this, mx, camera, d] {
			mx->setCameraSound(camera, true, d.value, d.name);
			refresh();
		});
	}
	menu.exec(QCursor::pos());
}

void SourcesPanel::removeCurrent()
{
	obs_sceneitem_t *it = current();
	if (!it)
		return;
	m_studio->makeFree(m_shot);
	obs_sceneitem_remove(it);
	emit itemSelected(nullptr);
	edited();
}

void SourcesPanel::addSource(obs_source_t *src)
{
	if (m_shot < 0 || !src)
		return;
	obs_sceneitem_t *it = m_studio->addToScene(m_shot, src);
	edited();
	if (it) {
		selectItem(it);
		emit itemSelected(it);
	}
}

void SourcesPanel::addExisting(obs_source_t *src)
{
	addSource(src);
}

void SourcesPanel::addMenu()
{
	if (m_shot < 0)
		return;
	QMenu menu(this);
	QAction *fresh = menu.addAction(srcicon::icon("camera"), T("Nouvelle source…  caméra, téléphone, écran, fenêtre, micro, son, page web, invité…"));
	QFont bold = fresh->font();
	bold.setBold(true);
	fresh->setFont(bold);
	connect(fresh, &QAction::triggered, this, [this] { emit newSourceWanted(m_shot); });
	menu.addAction(srcicon::icon("photo"), T("Photo ou vidéo…"), this, [this] {
		for (obs_source_t *s : SceneEditor::askPhotosOrVideos(this)) {
			addSource(s);
			obs_source_release(s);
		}
	});
	menu.addAction(srcicon::icon("web"), T("Lien (page web, vidéo, flux)…"), this, [this] {
		if (obs_source_t *s = SceneEditor::askLink(this)) {
			addSource(s);
			obs_source_release(s);
		}
	});
	menu.addAction(srcicon::icon("text"), T("Texte…"), this, [this] {
		if (obs_source_t *s = SceneEditor::askText(this)) {
			addSource(s);
			obs_source_release(s);
		}
	});
	menu.addAction(srcicon::icon("color"), T("Couleur…"), this, [this] {
		if (obs_source_t *s = SceneEditor::askColor(this)) {
			addSource(s);
			obs_source_release(s);
		}
	});
	QMenu *el = menu.addMenu(srcicon::icon("element"), T("Élément animé (horloge, compte à rebours, QR, texte défilant…)"));
	for (const element::Kind &k : element::kinds())
		el->addAction(k.glyph + "  " + k.label, this, [this, k] {
			if (obs_source_t *s = ElementDialog::create(k.id, this)) {
				addSource(s);
				obs_source_release(s);
			}
		});
	QMenu *sc = menu.addMenu(srcicon::icon("scene"), T("Une autre scène dans celle-ci"));
	const QVector<int> nest = m_studio->nestableScenes(m_shot);
	for (int i : nest)
		sc->addAction(srcicon::icon("scene"), m_studio->shots()[i].name, this, [this, i] {
			m_studio->makeFree(m_shot);
			obs_sceneitem_t *it = m_studio->addSceneToScene(m_shot, i);
			edited();
			if (it)
				selectItem(it);
		});
	if (nest.isEmpty())
		sc->addAction(T("Aucune autre scène"))->setEnabled(false);

	// Sources already made: one source can be in as many scenes as wanted.
	menu.addSeparator();
	QMenu *ex = menu.addMenu(T("Source déjà créée (la réutiliser ici)"));
	QVector<obs_source_t *> inScene;
	for (obs_sceneitem_t *it : items())
		inScene << frame::childOf(obs_sceneitem_get_source(it));
	int count = 0;
	for (obs_source_t *src : m_studio->library()) {
		QString glyph;
		const QString kind = sourceKind(src, &glyph);
		const int used = m_studio->scenesUsing(src);
		QString text = QString("%1   ·  %2").arg(QString::fromUtf8(obs_source_get_name(src)), kind);
		if (inScene.contains(src))
			text += T("  · déjà ici");
		else if (used)
			text += QString(T("  · dans %1 scène(s)")).arg(used);
		ex->addAction(srcicon::icon(src), text, this, [this, src] {
			if (m_studio->library().contains(src))
				addSource(src);
		});
		++count;
	}
	if (!count)
		ex->addAction(T("Aucune source pour l'instant"))->setEnabled(false);
	menu.exec(m_add->mapToGlobal(QPoint(0, -int(menu.sizeHint().height()) - 4)));
}

void SourcesPanel::itemMenu(obs_sceneitem_t *it, const QPoint &global)
{
	QMenu menu(this);
	if (it) {
		obs_source_t *src = frame::childOf(obs_sceneitem_get_source(it));
		menu.addAction(T("Tout devant"), this, [this] { moveCurrent(0); });
		menu.addAction(T("Monter d'un cran"), this, [this] { moveCurrent(1); });
		menu.addAction(T("Descendre d'un cran"), this, [this] { moveCurrent(2); });
		menu.addAction(T("Tout derrière"), this, [this] { moveCurrent(3); });
		menu.addSeparator();
		menu.addAction(obs_sceneitem_visible(it) ? T("Cacher") : T("Afficher"), this, [this, it] { toggleVisible(it); });
		menu.addAction(obs_sceneitem_locked(it) ? T("Déverrouiller") : T("Verrouiller"), this, [this, it] { toggleLocked(it); });
		menu.addAction(T("Plein écran"), this, [this, it] {
			m_studio->makeFree(m_shot);
			obs_video_info ovi = {};
			obs_get_video_info(&ovi);
			vec2 b = {float(ovi.base_width), float(ovi.base_height)}, pos = {b.x / 2, b.y / 2};
			obs_sceneitem_set_alignment(it, OBS_ALIGN_CENTER);
			if (obs_sceneitem_get_bounds_type(it) == OBS_BOUNDS_NONE)
				obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
			obs_sceneitem_set_bounds(it, &b);
			obs_sceneitem_set_pos(it, &pos);
			obs_sceneitem_set_rot(it, 0);
			edited();
		});
		menu.addAction(T("Déplacer à la souris sur l'image"), this, [this] { emit placingWanted(true); });
		menu.addSeparator();
		menu.addAction(T("Renommer…"), this, [this, src] {
			bool ok = false;
			const QString n = QInputDialog::getText(this, T("Renommer"), T("Nom de la source"), QLineEdit::Normal,
								QString::fromUtf8(obs_source_get_name(src)), &ok);
			if (ok && !n.trimmed().isEmpty()) {
				obs_source_set_name(src, n.trimmed().toUtf8().constData());
				edited();
			}
		});
		if (SceneEditor::isText(src))
			menu.addAction(T("Modifier le texte…"), this, [this, src] {
				bool ok = false;
				const QString t = QInputDialog::getMultiLineText(this, T("Modifier le texte"), T("Texte à afficher :"),
										 SceneEditor::textOf(src), &ok);
				if (ok && !t.trimmed().isEmpty()) {
					SceneEditor::setText(src, t);
					edited();
				}
			});
		addPhoneActions(menu, window(), src);
		if (CameraFormatDialog::offers(src))
			menu.addAction(T("Qualité de l'image : résolution, images par seconde…"), this, [this, src] {
				CameraFormatDialog dlg(src, window());
				dlg.exec();
			});
		if (obs_source_get_output_flags(src) & OBS_SOURCE_VIDEO)
			menu.addAction(T("Réglages de l'image (couleur, netteté…)…"), this, [this, src] {
				SourceTuneDialog dlg(src, window());
				dlg.exec();
			});
		menu.addAction(T("Filtres de la source…"), this, [this, src] {
			FiltersDialog dlg(src, window());
			dlg.exec();
		});
		menu.addSeparator();
		menu.addAction(T("Retirer de la scène"), this, &SourcesPanel::removeCurrent);
		menu.addSeparator();
	}
	if (m_shot >= 0) {
		menu.addAction(T("Filtres de la scène…"), this, [this] {
			if (obs_source_t *s = m_studio->shotSource(m_shot)) {
				FiltersDialog dlg(s, window());
				dlg.exec();
			}
		});
		menu.addAction(T("Composer la scène (cadres, masques, chiffres exacts)…  Q"), this,
			       [this] { emit composeWanted(m_shot); });
	}
	menu.exec(global);
}
