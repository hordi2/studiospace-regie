#include "studio.h"
#include "phonecam.h"
#include "undo.h"
#include "framesource.h"
#include "elementsource.h"
#include <graphics/matrix4.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <memory>
#include "ui/i18n.h"
#include <QMetaObject>
#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <cstring>

// Charter colours for the simulated cameras (ABGR as libobs expects).
static const uint32_t kTestColors[] = {0xFFFF5B1A, 0xFF460D0D, 0xFF573DFF, 0xFF5EC522,
				       0xFFFFA67E, 0xFF240B07, 0xFF46180D, 0xFFFFFFFF};
static const char *kTestNames[][3] = {
	{"Plan large", "CAM 1", "Duo"},  {"Grace", "CAM 2", "Gros plans"},
	{"Nadia", "CAM 3", "Gros plans"}, {"Plan ¾", "CAM 4", "Duo"},
	{"Dr Amani", "Invité · Goma", "Avec invité"}, {"Téléphone", "App · 4K", "Avec invité"},
	{"Générique", "Média", "Pause"}, {"Décor vide", "CAM 5", "Pause"}};

Studio::Studio(uint32_t width, uint32_t height, QObject *parent)
	: QObject(parent), m_width(width), m_height(height)
{
	m_session.start();
	m_baseTransition = m_transitionId;
	m_transition = obs_source_create_private(m_transitionId.toUtf8().constData(), "Transition", nullptr);
	obs_transition_set_size(m_transition, width, height);
	signal_handler_connect(obs_source_get_signal_handler(m_transition), "transition_stop",
			       &Studio::onTransitionStop, this);
	obs_set_output_source(0, m_transition);
	connect(&m_layoutTimer, &QTimer::timeout, this, &Studio::applyLayouts);
	m_layoutTimer.start(500);
}

Studio::~Studio()
{
	obs_set_output_source(0, nullptr);
	signal_handler_disconnect(obs_source_get_signal_handler(m_transition), "transition_stop",
				  &Studio::onTransitionStop, this);
	obs_source_release(m_transition);
	for (Shot &s : m_shots) {
		obs_source_dec_active(obs_scene_get_source(s.scene));
		obs_scene_release(s.scene);
	}
	for (obs_source_t *src : m_library)
		obs_source_release(src);
}

int Studio::addShot(const QString &name, const QString &subtitle, const QString &group,
		    obs_source_t *input)
{
	Shot s{name, subtitle, group, obs_scene_create_private(name.toUtf8().constData()), input};
	if (input) {
		obs_scene_add(s.scene, input);
		addToLibrary(input);
	}
	applyLayout(s, true);
	return insertShot(s);
}

int Studio::insertShot(const Shot &s)
{
	// In a régie every input stays live, not only the one on air: cameras,
	// phones and media keep playing so their tiles and the preview move.
	obs_source_inc_active(obs_scene_get_source(s.scene));
	m_shots.push_back(s);
	const int index = int(m_shots.size()) - 1;
	emit shotsChanged();
	if (m_program < 0)
		takeProgram(index);
	else if (m_preview < 0 || m_preview == m_program)
		setPreview(index);
	return index;
}

void Studio::addTestShots(int count, const QString &media)
{
	// Several files separated by commas: one per shot, in turn.
	const QStringList files = media.split(',', Qt::SkipEmptyParts);
	for (int i = 0; i < count; ++i) {
		const auto &n = kTestNames[i % 8];
		const QString file = files.isEmpty() ? QString() : files[i % files.size()];
		const QString name = i < 8 ? QString::fromUtf8(n[0]) : QString("Caméra %1").arg(i + 1);
		obs_data_t *d = obs_data_create();
		obs_source_t *src;
		if (!file.isEmpty()) {
			obs_data_set_string(d, "local_file", file.toUtf8().constData());
			obs_data_set_bool(d, "looping", true);
			obs_data_set_bool(d, "hw_decode", true);
			src = obs_source_create("ffmpeg_source", name.toUtf8().constData(), d, nullptr);
		} else {
			obs_data_set_int(d, "color", kTestColors[i % 8]);
			obs_data_set_int(d, "width", m_width);
			obs_data_set_int(d, "height", m_height);
			src = obs_source_create("color_source_v3", name.toUtf8().constData(), d, nullptr);
		}
		obs_data_release(d);
		addShot(name, QString::fromUtf8(n[1]), QString::fromUtf8(n[2]), src);
		obs_source_release(src); // the shot's scene keeps its own reference
	}
}

QStringList Studio::groups() const
{
	QStringList g;
	for (const Shot &s : m_shots)
		if (!s.group.isEmpty() && !g.contains(s.group))
			g << s.group;
	return g;
}

obs_source_t *Studio::shotSource(int i) const
{
	return i >= 0 && i < m_shots.size() ? obs_scene_get_source(m_shots[i].scene) : nullptr;
}

void Studio::setPreview(int i)
{
	if (i < 0 || i >= m_shots.size() || i == m_preview)
		return;
	m_preview = i;
	emit previewChanged(i);
}

void Studio::takeProgram(int index)
{
	obs_transition_set(m_transition, shotSource(index));
	if (m_insert) {
		m_insert = false;
		emit insertChanged(false);
	}
	emit programStarting(index, "cut", 0);
	const int old = m_program;
	m_program = index;
	emit programChanged(index);
	// Like a hardware switcher: the shot that left the air waits in preview.
	if (old >= 0 && old != index)
		setPreview(old);
	else if (m_preview == index || m_preview < 0)
		setPreview(m_shots.size() > 1 ? (index + 1) % int(m_shots.size()) : index);
}

void Studio::cut()
{
	if (m_preview < 0 || m_preview == m_program)
		return;
	m_manual = false;
	takeProgram(m_preview);
}

void Studio::autoTransition()
{
	if (m_preview < 0 || m_preview == m_program || inTransition())
		return;
	m_manual = false;
	// A scene can come on air with its own transition.
	const Shot &next = m_shots[m_preview];
	const QString want = next.transition.isEmpty() ? m_baseTransition : next.transition;
	if (!want.isEmpty() && want != m_transitionId)
		applyTransition(want, 0);
	const int ms = next.transitionMs > 0 ? next.transitionMs : m_durationMs;
	m_pendingProgram = m_preview;
	if (!obs_transition_start(m_transition, OBS_TRANSITION_MODE_AUTO, uint32_t(ms),
				  shotSource(m_preview))) {
		m_pendingProgram = -1;
		cut();
		return;
	}
	if (m_insert) {
		m_insert = false;
		emit insertChanged(false);
	}
	emit programStarting(m_preview, m_transitionId, ms);
}

void Studio::setTBar(double t)
{
	if (m_preview < 0 || m_preview == m_program)
		return;
	t = std::clamp(t, 0.0, 1.0);
	if (!m_manual) {
		if (t <= 0.0)
			return;
		m_manual = true;
		m_pendingProgram = m_preview;
		obs_transition_start(m_transition, OBS_TRANSITION_MODE_MANUAL, 0, shotSource(m_preview));
		emit programStarting(m_preview, "manuel", 0);
	}
	obs_transition_set_manual_time(m_transition, float(t));
}

void Studio::showInsert(obs_source_t *source)
{
	if (!source || inTransition())
		return;
	if (!obs_transition_start(m_transition, OBS_TRANSITION_MODE_AUTO, uint32_t(m_durationMs), source))
		obs_transition_set(m_transition, source);
	m_insert = true;
	emit insertChanged(true);
}

void Studio::endInsert()
{
	if (!m_insert)
		return;
	m_insert = false;
	if (m_program >= 0) {
		if (inTransition() || !obs_transition_start(m_transition, OBS_TRANSITION_MODE_AUTO, uint32_t(m_durationMs),
							     shotSource(m_program)))
			obs_transition_set(m_transition, shotSource(m_program));
		emit programStarting(m_program, m_transitionId, m_durationMs);
	}
	emit insertChanged(false);
}

bool Studio::inTransition() const
{
	return obs_transition_get_time(m_transition) < 1.0f && m_pendingProgram >= 0;
}

// Called from the libobs render thread when a transition ends.
void Studio::onTransitionStop(void *data, calldata_t *)
{
	auto *self = static_cast<Studio *>(data);
	QMetaObject::invokeMethod(self, [self] {
		if (self->m_pendingProgram < 0)
			return;
		const int index = self->m_pendingProgram;
		self->m_pendingProgram = -1;
		self->m_manual = false;
		const int old = self->m_program;
		self->m_program = index;
		emit self->programChanged(index);
		if (old >= 0 && old != index)
			self->setPreview(old);
	}, Qt::QueuedConnection);
}

QVector<TransitionKind> Studio::transitionKinds()
{
	// Ruban and Zoom are StudioSpace's own transitions (core/transitions.cpp).
	return {{"studiospace_ruban", T("Ruban")},
		{"fade_transition", T("Fondu")},
		{"slide_transition", T("Glissé")},
		{"swipe_transition", T("Balayage")},
		{"studiospace_zoom", T("Zoom")},
		{kStinger, T("Vidéo logo")}};
}

QVector<Studio::TransitionChoice> Studio::allTransitions()
{
	QVector<TransitionChoice> v;
	auto add = [&v](const QString &key, const QString &label, const QString &family) { v.push_back({key, label, family}); };
	add("cut_transition", T("Coupe sèche"), T("Essentiels"));
	add("fade_transition", T("Fondu"), T("Essentiels"));
	add("fade_to_color_transition:000000", T("Fondu au noir"), T("Essentiels"));
	add("fade_to_color_transition:FFFFFF", T("Fondu au blanc"), T("Essentiels"));
	add("fade_to_color_transition:1A5BFF", T("Fondu au bleu StudioSpace"), T("Essentiels"));
	add("studiospace_ruban", T("Ruban StudioSpace"), T("StudioSpace"));
	add("studiospace_zoom", T("Zoom dans la scène"), T("StudioSpace"));
	add(kStinger, T("Vidéo logo (stinger)"), T("StudioSpace"));
	const struct { const char *dir, *label; } dirs[] = {{"left", "vers la gauche"}, {"right", "vers la droite"},
							    {"up", "vers le haut"}, {"down", "vers le bas"}};
	for (const auto &d : dirs)
		add(QString("slide_transition:%1").arg(d.dir), T("Glissé ") + T(d.label), T("Mouvement"));
	for (const auto &d : dirs)
		add(QString("swipe_transition:%1").arg(d.dir), T("Balayage ") + T(d.label), T("Mouvement"));
	for (const auto &d : dirs)
		add(QString("swipe_transition:%1:in").arg(d.dir), T("Recouvrement ") + T(d.label), T("Mouvement"));
	// Wipe shapes shipped with libobs (obs-transitions/luma_wipes).
	const struct { const char *file, *label; } wipes[] = {
		{"linear-h.png", "Volet horizontal"}, {"linear-v.png", "Volet vertical"},
		{"linear-topleft.png", "Volet en diagonale ↘"}, {"linear-topright.png", "Volet en diagonale ↙"},
		{"barndoor-h.png", "Portes horizontales"}, {"barndoor-v.png", "Portes verticales"},
		{"barndoor-topleft.png", "Portes en diagonale ↘"}, {"barndoor-botleft.png", "Portes en diagonale ↗"},
		{"iris.png", "Iris"}, {"circles.png", "Cercles"}, {"clock.png", "Horloge"}, {"spiral.png", "Spirale"},
		{"fan.png", "Éventail"}, {"burst.png", "Éclat"}, {"square.png", "Carré"}, {"squares.png", "Carrés"},
		{"box-topleft.png", "Boîte depuis ↖"}, {"box-topright.png", "Boîte depuis ↗"},
		{"box-botleft.png", "Boîte depuis ↙"}, {"box-botright.png", "Boîte depuis ↘"},
		{"blinds-h.png", "Stores"}, {"stripes.png", "Rayures"}, {"strips-h.png", "Bandes horizontales"},
		{"strips-v.png", "Bandes verticales"}, {"checkerboard-small.png", "Damier"},
		{"zigzag-h.png", "Zigzag horizontal"}, {"zigzag-v.png", "Zigzag vertical"},
		{"parallel-zigzag-h.png", "Zigzags parallèles"}, {"parallel-zigzag-v.png", "Zigzags verticaux"},
		{"sinus9.png", "Vagues"}, {"curtain.png", "Rideau"}, {"cloud.png", "Nuage"},
		{"watercolor.png", "Aquarelle"}, {"fractal.png", "Fractale"}};
	for (const auto &w : wipes)
		add(QString("luma_wipe_transition:%1").arg(w.file), T(w.label), T("Formes"));
	return v;
}

QString Studio::transitionLabel(const QString &key)
{
	for (const TransitionChoice &c : allTransitions())
		if (c.key == key)
			return c.label;
	for (const auto &k : transitionKinds())
		if (k.id == key)
			return k.label;
	return key;
}

void Studio::setTransition(const QString &id)
{
	m_baseTransition = id;
	applyTransition(id, 0);
}

void Studio::applyTransition(const QString &key, int)
{
	const QString id = key.section(':', 0, 0);
	if ((key == m_transitionId && id != kStinger) || inTransition() || id.isEmpty())
		return;
	obs_data_t *settings = obs_data_create();
	if (id == kStinger) {
		if (m_stingerFile.isEmpty()) {
			obs_data_release(settings);
			return;
		}
		obs_data_set_string(settings, "path", m_stingerFile.toUtf8().constData());
		obs_data_set_int(settings, "tp_type", 0); // cut point given in time
		obs_data_set_int(settings, "transition_point", m_stingerPointMs);
		obs_data_set_bool(settings, "hw_decode", true);
	} else if (id == "slide_transition" || id == "swipe_transition") {
		obs_data_set_string(settings, "direction", key.section(':', 1, 1).toUtf8().constData());
		if (id == "swipe_transition")
			obs_data_set_bool(settings, "swipe_in", key.section(':', 2, 2) == "in");
	} else if (id == "luma_wipe_transition") {
		obs_data_set_string(settings, "luma_image", key.section(':', 1).toUtf8().constData());
		obs_data_set_double(settings, "luma_softness", 0.08);
	} else if (id == "fade_to_color_transition") {
		const uint32_t rgb = key.section(':', 1, 1).toUInt(nullptr, 16);
		// libobs colours are ABGR.
		const uint32_t abgr = 0xFF000000u | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
		obs_data_set_int(settings, "color", abgr);
		obs_data_set_int(settings, "switch_point", 50);
	}
	obs_source_t *next = obs_source_create_private(id.toUtf8().constData(), "Transition", settings);
	obs_data_release(settings);
	if (!next)
		return;
	obs_transition_set_size(next, m_width, m_height);
	signal_handler_disconnect(obs_source_get_signal_handler(m_transition), "transition_stop",
				  &Studio::onTransitionStop, this);
	obs_transition_swap_begin(next, m_transition);
	obs_transition_set(next, shotSource(m_program));
	obs_set_output_source(0, next);
	obs_transition_swap_end(next, m_transition);
	obs_source_release(m_transition);
	m_transition = next;
	signal_handler_connect(obs_source_get_signal_handler(m_transition), "transition_stop",
			       &Studio::onTransitionStop, this);
	m_transitionId = key;
	emit transitionChanged();
}

void Studio::setSceneTransition(int shot, const QString &key, int ms)
{
	if (shot < 0 || shot >= m_shots.size())
		return;
	m_shots[shot].transition = key;
	m_shots[shot].transitionMs = ms;
	emit layoutChanged();
}

void Studio::setStinger(const QString &file, int cutPointMs)
{
	m_stingerFile = file;
	m_stingerPointMs = cutPointMs;
	setTransition(kStinger);
}

void Studio::addMarker(Marker::Kind kind, const QString &title)
{
	Marker m{kind, m_session.elapsed(), m_program >= 0 ? m_shots[m_program].name : QString(), title};
	if (kind == Marker::Chapter && title.isEmpty()) {
		int n = 1;
		for (const Marker &o : m_markers)
			n += o.kind == Marker::Chapter;
		m.title = QString(T("Chapitre %1")).arg(n);
	}
	m_markers.push_back(m);
	emit markerAdded(m);
}

void Studio::setMarkerTitle(int i, const QString &title)
{
	if (i < 0 || i >= m_markers.size())
		return;
	m_markers[i].title = title;
	emit markersChanged();
}

void Studio::removeMarker(int i)
{
	if (i < 0 || i >= m_markers.size())
		return;
	m_markers.removeAt(i);
	emit markersChanged();
}

void Studio::removeShot(int i)
{
	if (i < 0 || i >= m_shots.size() || inTransition())
		return;
	const bool wasProgram = i == m_program;
	if (m_undo && !m_undo->replaying()) {
		// The step keeps the shot's scene alive until it is forgotten.
		Shot kept = m_shots[i];
		std::shared_ptr<obs_scene_t> hold(obs_scene_get_ref(kept.scene), obs_scene_release);
		m_undo->push(QString(T("suppression du plan « %1 »")).arg(kept.name),
			     [this, i, kept, hold] { restoreShot(i, kept); }, [this, i] { removeShot(i); });
	}
	obs_source_dec_active(obs_scene_get_source(m_shots[i].scene));
	obs_scene_release(m_shots[i].scene);
	m_shots.removeAt(i);
	auto shift = [i](int v) { return v > i ? v - 1 : (v == i ? -1 : v); };
	m_program = shift(m_program);
	m_preview = shift(m_preview);
	if (m_shots.isEmpty()) {
		obs_transition_set(m_transition, nullptr);
		m_program = m_preview = -1;
	} else if (wasProgram || m_program < 0) {
		m_program = -1;
		takeProgram(m_preview >= 0 ? m_preview : 0);
	}
	if (m_preview < 0 && !m_shots.isEmpty())
		m_preview = m_program;
	emit shotsChanged();
	emit programChanged(m_program);
	emit previewChanged(m_preview);
}

void Studio::restoreShot(int at, const Shot &s)
{
	at = std::clamp(at, 0, int(m_shots.size()));
	Shot copy = s;
	copy.scene = obs_scene_get_ref(s.scene); // the list owns one reference
	obs_source_inc_active(obs_scene_get_source(copy.scene));
	m_shots.insert(at, copy);
	if (m_program >= at)
		++m_program;
	if (m_preview >= at)
		++m_preview;
	if (m_program < 0)
		takeProgram(at);
	emit shotsChanged();
	emit programChanged(m_program);
	emit previewChanged(m_preview);
}

void Studio::renameShot(int i, const QString &name)
{
	if (i < 0 || i >= m_shots.size() || name.trimmed().isEmpty())
		return;
	if (m_undo) {
		const QString before = m_shots[i].name, after = name.trimmed();
		m_undo->push(T("nouveau nom du plan"), [this, i, before] { renameShot(i, before); },
			     [this, i, after] { renameShot(i, after); }, QString("nom:%1").arg(i));
	}
	m_shots[i].name = name.trimmed();
	emit shotsChanged();
}

// ---------------------------------------------------------------------------
// Layouts: views (zoom inside the picture) and compositions.

static QVector<obs_sceneitem_t *> itemsOf(obs_scene_t *scene)
{
	QVector<obs_sceneitem_t *> items;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(item);
			return true;
		},
		&items);
	return items; // bottom to top
}

// Fills the box (x, y, w, h) with the item's source, cropping what overflows.
static void fillBox(obs_sceneitem_t *item, float x, float y, float w, float h)
{
	obs_source_t *src = obs_sceneitem_get_source(item);
	const float iw = float(obs_source_get_width(src)), ih = float(obs_source_get_height(src));
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	if (iw <= 0 || ih <= 0)
		return;
	obs_sceneitem_crop crop = {};
	if (iw / ih > w / h) {
		const float keep = ih * w / h;
		crop.left = crop.right = int((iw - keep) / 2);
	} else {
		const float keep = iw * h / w;
		crop.top = crop.bottom = int((ih - keep) / 2);
	}
	obs_sceneitem_set_crop(item, &crop);
	const float cw = iw - crop.left - crop.right, ch = ih - crop.top - crop.bottom;
	vec2 scale = {w / cw, h / ch}, pos = {x, y};
	obs_sceneitem_set_scale(item, &scale);
	obs_sceneitem_set_pos(item, &pos);
}

void Studio::applyLayout(Shot &s, bool force)
{
	if (s.layout.kind == "libre")
		return; // placed by hand in the scene editor
	const auto items = itemsOf(s.scene);
	if (items.isEmpty())
		return;
	obs_source_t *first = obs_sceneitem_get_source(items[0]);
	const QSize size(int(obs_source_get_width(first)), int(obs_source_get_height(first)));
	if (!force && size == s.applied)
		return;
	s.applied = size;
	const float W = float(m_width), H = float(m_height);
	const QString &k = s.layout.kind;

	if (k == "single") {
		obs_sceneitem_t *item = items[0];
		const float iw = float(size.width()), ih = float(size.height());
		obs_sceneitem_crop none = {};
		obs_sceneitem_set_crop(item, &none);
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
		if (iw <= 0 || ih <= 0)
			return;
		// Whole picture fits the canvas at zoom 1; the view centre stays on screen.
		const float base = std::min(W / iw, H / ih);
		const float sc = base * float(std::max(1.0, s.layout.zoom));
		const float dw = iw * sc, dh = ih * sc;
		float x = W / 2 - float(s.layout.cx) * dw, y = H / 2 - float(s.layout.cy) * dh;
		x = dw >= W ? std::clamp(x, W - dw, 0.0f) : (W - dw) / 2;
		y = dh >= H ? std::clamp(y, H - dh, 0.0f) : (H - dh) / 2;
		vec2 scale = {sc, sc}, pos = {x, y};
		obs_sceneitem_set_scale(item, &scale);
		obs_sceneitem_set_pos(item, &pos);
	} else if (k == "duo") {
		for (int i = 0; i < items.size() && i < 2; ++i)
			fillBox(items[i], i * W / 2, 0, W / 2, H);
	} else if (k == "trio") {
		for (int i = 0; i < items.size() && i < 3; ++i)
			fillBox(items[i], i * W / 3, 0, W / 3, H);
	} else if (k == "pip") {
		fillBox(items[0], 0, 0, W, H);
		if (items.size() > 1) {
			const float w = W * 0.30f, h = H * 0.30f, m = H * 0.045f;
			fillBox(items[1], W - w - m, H - h - m, w, h);
		}
	}
}

void Studio::applyLayouts()
{
	for (Shot &s : m_shots)
		applyLayout(s, false);
}

int Studio::slotsFor(const QString &kind)
{
	return kind == "trio" ? 3 : (kind == "duo" || kind == "pip") ? 2 : 1;
}

int Studio::duplicateAsView(int i)
{
	if (i < 0 || i >= m_shots.size() || !m_shots[i].input)
		return -1;
	const Shot &from = m_shots[i];
	Shot s{from.name + " · vue", from.subtitle, from.group,
	       obs_scene_create_private((from.name + " vue").toUtf8().constData()), from.input};
	obs_scene_add(s.scene, from.input);
	s.layout.zoom = std::min(1.5, std::max(1.2, losslessZoom(i)));
	applyLayout(s, true);
	return insertShot(s);
}

void Studio::setView(int i, double zoom, double cx, double cy)
{
	if (i < 0 || i >= m_shots.size() || m_shots[i].layout.kind != "single")
		return;
	Shot &s = m_shots[i];
	if (m_undo) {
		const ShotLayout before = s.layout;
		m_undo->push(T("cadrage du plan"), [this, i, before] { setView(i, before.zoom, before.cx, before.cy); },
			     [this, i, zoom, cx, cy] { setView(i, zoom, cx, cy); }, QString("cadrage:%1").arg(i));
	}
	s.layout.zoom = std::clamp(zoom, 1.0, 8.0);
	s.layout.cx = std::clamp(cx, 0.0, 1.0);
	s.layout.cy = std::clamp(cy, 0.0, 1.0);
	applyLayout(s, true);
	emit layoutChanged();
}

void Studio::followView(int i, double cx, double cy, double zoom)
{
	if (i < 0 || i >= m_shots.size() || m_shots[i].layout.kind != "single")
		return;
	Shot &s = m_shots[i];
	if (zoom > 0)
		s.layout.zoom = std::clamp(zoom, 1.0, 8.0);
	s.layout.cx = std::clamp(cx, 0.0, 1.0);
	s.layout.cy = std::clamp(cy, 0.0, 1.0);
	applyLayout(s, true);
	emit layoutChanged();
}

double Studio::losslessZoom(int i) const
{
	if (i < 0 || i >= m_shots.size() || !m_shots[i].input)
		return 1.0;
	const double iw = obs_source_get_width(m_shots[i].input), ih = obs_source_get_height(m_shots[i].input);
	if (iw <= 0 || ih <= 0)
		return 1.0;
	// At zoom z one input pixel covers base*z canvas pixels; lossless while <= 1.
	const double base = std::min(m_width / iw, m_height / ih);
	return std::max(1.0, 1.0 / base);
}

int Studio::addComposition(const QString &name, const QString &kind, const QVector<obs_source_t *> &inputs,
			   const QString &group)
{
	if (inputs.isEmpty())
		return -1;
	const QString subtitle = kind == "duo" ? "Duo" : kind == "trio" ? "Trio" : "Incrustation";
	Shot s{name, subtitle, group, obs_scene_create_private(name.toUtf8().constData()), inputs[0]};
	s.layout.kind = kind;
	for (obs_source_t *in : inputs)
		if (in) {
			obs_scene_add(s.scene, in);
			addToLibrary(in);
		}
	applyLayout(s, true);
	return insertShot(s);
}

// ---------------------------------------------------------------------------
// Project file (version 2): the inputs once, then each shot with its scene.

bool Studio::save(const QString &path) const
{
	obs_data_t *root = obs_data_create();
	obs_data_set_int(root, "version", 3);
	// Version 3: every source of the library once (also the ones no scene
	// shows), then each scene; free scenes list their elements.
	obs_data_array_t *sources = obs_data_array_create();
	for (obs_source_t *src : m_library) {
		obs_data_t *d = obs_save_source(src);
		obs_data_array_push_back(sources, d);
		obs_data_release(d);
	}
	obs_data_array_t *arr = obs_data_array_create();
	for (int si = 0; si < m_shots.size(); ++si) {
		const Shot &s = m_shots[si];
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "name", s.name.toUtf8().constData());
		obs_data_set_string(item, "subtitle", s.subtitle.toUtf8().constData());
		obs_data_set_string(item, "group", s.group.toUtf8().constData());
		obs_data_set_string(item, "layout", s.layout.kind.toUtf8().constData());
		obs_data_set_double(item, "zoom", s.layout.zoom);
		obs_data_set_double(item, "cx", s.layout.cx);
		obs_data_set_double(item, "cy", s.layout.cy);
		obs_data_set_string(item, "transition", s.transition.toUtf8().constData());
		obs_data_set_int(item, "transition_ms", s.transitionMs);
		obs_data_array_t *filters = saveFilters(obs_scene_get_source(s.scene));
		obs_data_set_array(item, "filters", filters);
		obs_data_array_release(filters);
		if (s.layout.kind == "libre") {
			const QByteArray json = QJsonDocument(sceneState(si)).toJson(QJsonDocument::Compact);
			obs_data_set_string(item, "items", json.constData());
		} else {
			obs_data_array_t *names = obs_data_array_create();
			for (obs_sceneitem_t *it : itemsOf(s.scene)) {
				obs_data_t *n = obs_data_create();
				obs_data_set_string(n, "source",
						    obs_source_get_name(frame::childOf(obs_sceneitem_get_source(it))));
				obs_data_array_push_back(names, n);
				obs_data_release(n);
			}
			obs_data_set_array(item, "inputs", names);
			obs_data_array_release(names);
		}
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(root, "sources", sources);
	obs_data_set_array(root, "shots", arr);
	obs_data_set_int(root, "program", m_program);
	obs_data_set_int(root, "preview", m_preview);
	obs_data_set_string(root, "transition", m_baseTransition.toUtf8().constData());
	obs_data_set_int(root, "duration_ms", m_durationMs);
	obs_data_set_string(root, "stinger_file", m_stingerFile.toUtf8().constData());
	obs_data_set_int(root, "stinger_point_ms", m_stingerPointMs);
	obs_data_array_release(sources);
	obs_data_array_release(arr);
	QDir().mkpath(QFileInfo(path).absolutePath());
	const bool ok = obs_data_save_json_safe(root, path.toUtf8().constData(), "tmp", "bak");
	obs_data_release(root);
	return ok;
}

bool Studio::load(const QString &path)
{
	obs_data_t *root = obs_data_create_from_json_file_safe(path.toUtf8().constData(), "bak");
	if (!root)
		return false;
	// Inputs first; shots then point at them by name.
	QVector<obs_source_t *> loaded;
	obs_data_array_t *sources = obs_data_get_array(root, "sources");
	for (size_t i = 0; i < obs_data_array_count(sources); ++i) {
		obs_data_t *d = obs_data_array_item(sources, i);
		phonecam::parkOnLoad(d); // an iPhone opens only when asked
		if (obs_source_t *src = obs_load_source(d)) {
			loaded.push_back(src);
			addToLibrary(src);
		}
		obs_data_release(d);
	}
	obs_data_array_release(sources);
	auto byName = [&loaded](const char *name) -> obs_source_t * {
		for (obs_source_t *s : loaded)
			if (strcmp(obs_source_get_name(s), name) == 0)
				return s;
		return nullptr;
	};

	QVector<QPair<int, QJsonArray>> pendingFree;
	obs_data_array_t *arr = obs_data_get_array(root, "shots");
	for (size_t i = 0; i < obs_data_array_count(arr); ++i) {
		obs_data_t *item = obs_data_array_item(arr, i);
		const QString name = QString::fromUtf8(obs_data_get_string(item, "name"));
		Shot s{name, QString::fromUtf8(obs_data_get_string(item, "subtitle")),
		       QString::fromUtf8(obs_data_get_string(item, "group")),
		       obs_scene_create_private(name.toUtf8().constData()), nullptr};
		if (obs_data_t *old = obs_data_get_obj(item, "input")) {
			// Version 1 file: one input stored inside the shot.
			phonecam::parkOnLoad(old);
			if (obs_source_t *src = obs_load_source(old)) {
				loaded.push_back(src);
				addToLibrary(src);
				s.input = src;
				obs_scene_add(s.scene, src);
			}
			obs_data_release(old);
		} else {
			s.layout.kind = QString::fromUtf8(obs_data_get_string(item, "layout"));
			if (s.layout.kind.isEmpty())
				s.layout.kind = "single";
			s.layout.zoom = obs_data_get_double(item, "zoom");
			s.layout.cx = obs_data_get_double(item, "cx");
			s.layout.cy = obs_data_get_double(item, "cy");
			if (s.layout.zoom < 1.0) {
				s.layout.zoom = 1.0;
				s.layout.cx = s.layout.cy = 0.5;
			}
			obs_data_array_t *names = obs_data_get_array(item, "inputs");
			for (size_t j = 0; j < obs_data_array_count(names); ++j) {
				obs_data_t *n = obs_data_array_item(names, j);
				if (obs_source_t *src = byName(obs_data_get_string(n, "source"))) {
					obs_scene_add(s.scene, src);
					if (!s.input)
						s.input = src;
				}
				obs_data_release(n);
			}
			obs_data_array_release(names);
		}
		s.transition = QString::fromUtf8(obs_data_get_string(item, "transition"));
		s.transitionMs = int(obs_data_get_int(item, "transition_ms"));
		obs_data_array_t *filters = obs_data_get_array(item, "filters");
		loadFilters(obs_scene_get_source(s.scene), filters);
		obs_data_array_release(filters);
		if (s.layout.kind == "libre") {
			// Filled once every scene exists: a scene can hold another one.
			const QByteArray json = obs_data_get_string(item, "items");
			pendingFree.append({insertShot(s), QJsonDocument::fromJson(json).array()});
		} else {
			applyLayout(s, true);
			insertShot(s);
		}
		obs_data_release(item);
	}
	obs_data_array_release(arr);
	for (const auto &p : pendingFree)
		setSceneState(p.first, p.second);
	for (obs_source_t *src : loaded)
		obs_source_release(src); // the scenes hold their own references
	m_stingerFile = QString::fromUtf8(obs_data_get_string(root, "stinger_file"));
	if (const int sp = int(obs_data_get_int(root, "stinger_point_ms")))
		m_stingerPointMs = sp;
	setTransition(QString::fromUtf8(obs_data_get_string(root, "transition")));
	if (const int d = int(obs_data_get_int(root, "duration_ms")))
		m_durationMs = d;
	const int pg = int(obs_data_get_int(root, "program"));
	const int pv = int(obs_data_get_int(root, "preview"));
	if (pg >= 0 && pg < m_shots.size() && pg != m_program) {
		setPreview(pg);
		cut();
	}
	if (pv >= 0 && pv < m_shots.size())
		setPreview(pv);
	obs_data_release(root);
	return true;
}

static bool sceneHas(obs_scene_t *scene, obs_source_t *input, int depth)
{
	if (!scene || depth > 4)
		return false;
	struct Ctx {
		obs_source_t *input;
		int depth;
		bool found;
	} ctx{input, depth, false};
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
			auto *c = static_cast<Ctx *>(p);
			obs_source_t *src = frame::childOf(obs_sceneitem_get_source(item));
			if (src == c->input && obs_sceneitem_visible(item))
				c->found = true;
			else if (obs_scene_t *sub = obs_scene_from_source(src))
				c->found = sceneHas(sub, c->input, c->depth + 1);
			return !c->found;
		},
		&ctx);
	return ctx.found;
}

bool Studio::onProgram(obs_source_t *input) const
{
	if (!input || m_program < 0 || m_program >= m_shots.size())
		return false;
	const Shot &s = m_shots[m_program];
	return s.input == input || sceneHas(s.scene, input, 0);
}

bool Studio::shotShows(int shot, obs_source_t *input) const
{
	if (!input || shot < 0 || shot >= m_shots.size())
		return false;
	return m_shots[shot].input == input || sceneHas(m_shots[shot].scene, input, 0);
}

// ---------------------------------------------------------------------------
// Source library and free scenes.

static obs_source_t *findInput(const QVector<obs_source_t *> &lib, const QString &name)
{
	const QByteArray n = name.toUtf8();
	for (obs_source_t *s : lib)
		if (strcmp(obs_source_get_name(s), n.constData()) == 0)
			return s;
	return nullptr;
}

void Studio::addToLibrary(obs_source_t *src)
{
	src = frame::childOf(src);
	if (!src || m_library.contains(src) || obs_scene_from_source(src))
		return;
	// Elements of scenes are found again by name: keep names unique.
	const QString base = QString::fromUtf8(obs_source_get_name(src));
	QString name = base;
	for (int n = 2; findInput(m_library, name); ++n)
		name = QString("%1 %2").arg(base).arg(n);
	if (name != base)
		obs_source_set_name(src, name.toUtf8().constData());
	m_library.push_back(obs_source_get_ref(src));
	emit libraryChanged();
}

int Studio::scenesUsing(obs_source_t *src) const
{
	int n = 0;
	for (const Shot &s : m_shots)
		for (obs_sceneitem_t *it : itemsOf(s.scene))
			if (frame::childOf(obs_sceneitem_get_source(it)) == src) {
				++n;
				break;
			}
	return n;
}

void Studio::removeFromLibrary(obs_source_t *src)
{
	if (!m_library.contains(src))
		return;
	for (int i = 0; i < m_shots.size(); ++i) {
		bool touched = false;
		for (obs_sceneitem_t *it : itemsOf(m_shots[i].scene))
			if (frame::childOf(obs_sceneitem_get_source(it)) == src) {
				obs_sceneitem_remove(it);
				touched = true;
			}
		if (touched) {
			refreshInput(m_shots[i]);
			emit sceneChanged(i);
		}
	}
	m_library.removeAll(src);
	obs_source_release(src);
	emit libraryChanged();
	emit layoutChanged();
}

void Studio::refreshInput(Shot &s)
{
	// The scene's "main input" (camera bar, tracking…): its biggest element.
	obs_source_t *best = nullptr;
	double area = -1;
	for (obs_sceneitem_t *it : itemsOf(s.scene)) {
		if (!obs_sceneitem_visible(it))
			continue;
		matrix4 m;
		obs_sceneitem_get_box_transform(it, &m);
		const double a = std::abs(double(m.x.x) * m.y.y - double(m.x.y) * m.y.x);
		if (a > area) {
			area = a;
			best = frame::childOf(obs_sceneitem_get_source(it));
		}
	}
	s.input = best;
}

int Studio::addScene(const QString &name, const QString &group)
{
	Shot s{name, T("Scène"), group.isEmpty() ? T("Scènes") : group, obs_scene_create_private(name.toUtf8().constData()),
	       nullptr};
	s.layout.kind = "libre";
	return insertShot(s);
}

// Any element as "centre + box": alignment centre, size in the bounds box, so
// the scene editor can move, size and turn it around its middle.
static void normalizeItem(obs_sceneitem_t *item, float W, float H)
{
	matrix4 m;
	obs_sceneitem_get_box_transform(item, &m);
	const float w = std::hypot(m.x.x, m.x.y), h = std::hypot(m.y.x, m.y.y);
	if (w < 1 || h < 1) {
		// Size not known yet (a camera that has not started): whole picture.
		obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
		obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
		vec2 b = {W, H}, pos = {W / 2, H / 2}, one = {1, 1};
		obs_sceneitem_set_bounds(item, &b);
		obs_sceneitem_set_pos(item, &pos);
		obs_sceneitem_set_scale(item, &one);
		return;
	}
	const float cx = m.t.x + (m.x.x + m.y.x) / 2, cy = m.t.y + (m.x.y + m.y.y) / 2;
	const float rot = std::atan2(m.x.y, m.x.x) * 180.0f / float(M_PI);
	vec2 sc;
	obs_sceneitem_get_scale(item, &sc);
	const bool stretched = obs_sceneitem_get_bounds_type(item) == OBS_BOUNDS_STRETCH ||
			       (obs_sceneitem_get_bounds_type(item) == OBS_BOUNDS_NONE && std::abs(sc.x - sc.y) > 0.001f);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds_type(item, stretched ? OBS_BOUNDS_STRETCH : OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	vec2 b = {w, h}, pos = {cx, cy}, one = {1, 1};
	obs_sceneitem_set_bounds(item, &b);
	obs_sceneitem_set_scale(item, &one);
	obs_sceneitem_set_rot(item, rot);
	obs_sceneitem_set_pos(item, &pos);
}

void Studio::makeFree(int shot)
{
	if (shot < 0 || shot >= m_shots.size() || m_shots[shot].layout.kind == "libre")
		return;
	Shot &s = m_shots[shot];
	applyLayout(s, true);
	for (obs_sceneitem_t *it : itemsOf(s.scene))
		normalizeItem(it, float(m_width), float(m_height));
	s.layout.kind = "libre";
	if (s.subtitle != T("Scène") && s.subtitle.isEmpty())
		s.subtitle = T("Scène");
	emit layoutChanged();
}

obs_sceneitem_t *Studio::addToScene(int shot, obs_source_t *src)
{
	if (shot < 0 || shot >= m_shots.size() || !src)
		return nullptr;
	makeFree(shot);
	addToLibrary(src);
	Shot &s = m_shots[shot];
	const int before = int(itemsOf(s.scene).size());
	obs_sceneitem_t *item = obs_scene_add(s.scene, src);
	if (!item)
		return nullptr;
	const float W = float(m_width), H = float(m_height);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	// First element: the whole picture. Next ones: half size, a little
	// further each time so they do not hide each other.
	vec2 b = {W, H}, pos = {W / 2, H / 2};
	if (before > 0) {
		const float step = float((before - 1) % 5) * 0.05f;
		b = {W * 0.45f, H * 0.45f};
		pos = {W * (0.62f + step * 0.5f), H * (0.55f + step)};
		// Pictures and videos already known: box of their own shape.
		const float iw = float(obs_source_get_width(src)), ih = float(obs_source_get_height(src));
		if (iw > 0 && ih > 0)
			b = iw / ih > W / H ? vec2{W * 0.45f, W * 0.45f * ih / iw} : vec2{H * 0.45f * iw / ih, H * 0.45f};
	}
	else if (obs_source_get_width(src) > 0)
		// The background fills the whole picture, without black bars.
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_OUTER);
	// Clocks, shapes, tickers…: their own size, at their usual place.
	const QString kind = element::kindOf(src);
	if (!kind.isEmpty() && kind != "degrade") {
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
		const float k = H / 1080.f;
		b = {float(obs_source_get_width(src)) * k, float(obs_source_get_height(src)) * k};
		if (kind == "defilant")
			pos = {W / 2, H - b.y / 2};
		else if (kind == "horloge")
			pos = {W - b.x / 2 - 40 * k, b.y / 2 + 40 * k};
		else if (kind == "qr")
			pos = {W - b.x / 2 - 60 * k, H - b.y / 2 - 140 * k};
		else if (kind == "visualiseur")
			pos = {W / 2, H - b.y / 2 - 120 * k};
		else
			pos = {W / 2, H / 2};
	}
	obs_sceneitem_set_bounds(item, &b);
	obs_sceneitem_set_pos(item, &pos);
	refreshInput(s);
	emit sceneChanged(shot);
	emit layoutChanged();
	return item;
}

static bool sceneHas(obs_scene_t *scene, obs_source_t *input, int depth);

static QJsonObject itemState(obs_sceneitem_t *it)
{
	QJsonObject o;
	obs_source_t *src = obs_sceneitem_get_source(it);
	o["source"] = QString::fromUtf8(obs_source_get_name(frame::childOf(src)));
	if (frame::isFrame(src)) {
		obs_data_t *d = obs_source_get_settings(src);
		o["cadre"] = QJsonDocument::fromJson(obs_data_get_json(d)).object();
		obs_data_release(d);
	}
	vec2 pos, sc, b;
	obs_sceneitem_get_pos(it, &pos);
	obs_sceneitem_get_scale(it, &sc);
	obs_sceneitem_get_bounds(it, &b);
	obs_sceneitem_crop c;
	obs_sceneitem_get_crop(it, &c);
	o["x"] = pos.x;
	o["y"] = pos.y;
	o["sx"] = sc.x;
	o["sy"] = sc.y;
	o["rot"] = obs_sceneitem_get_rot(it);
	o["align"] = int(obs_sceneitem_get_alignment(it));
	o["bt"] = int(obs_sceneitem_get_bounds_type(it));
	o["balign"] = int(obs_sceneitem_get_bounds_alignment(it));
	o["bw"] = b.x;
	o["bh"] = b.y;
	o["crop"] = QJsonArray{c.left, c.top, c.right, c.bottom};
	o["visible"] = obs_sceneitem_visible(it);
	o["locked"] = obs_sceneitem_locked(it);
	return o;
}

QJsonArray Studio::sceneState(int shot) const
{
	QJsonArray a;
	if (shot < 0 || shot >= m_shots.size())
		return a;
	for (obs_sceneitem_t *it : itemsOf(m_shots[shot].scene)) {
		QJsonObject o = itemState(it);
		// A scene inside this scene: found again by the scene's name.
		if (obs_scene_t *sub = obs_scene_from_source(obs_sceneitem_get_source(it)))
			for (const Shot &other : m_shots)
				if (other.scene == sub)
					o["scene"] = other.name;
		a.append(o);
	}
	return a;
}

QVector<int> Studio::nestableScenes(int shot) const
{
	QVector<int> out;
	if (shot < 0 || shot >= m_shots.size())
		return out;
	obs_source_t *self = obs_scene_get_source(m_shots[shot].scene);
	for (int i = 0; i < m_shots.size(); ++i)
		if (i != shot && !sceneHas(m_shots[i].scene, self, 0))
			out.append(i);
	return out;
}

obs_sceneitem_t *Studio::addSceneToScene(int shot, int other)
{
	if (!nestableScenes(shot).contains(other))
		return nullptr;
	makeFree(shot);
	obs_source_t *sub = obs_scene_get_source(m_shots[other].scene);
	obs_sceneitem_t *item = obs_scene_add(m_shots[shot].scene, sub);
	if (!item)
		return nullptr;
	// The whole picture of the other scene, full size: move and resize it after.
	vec2 b = {float(m_width), float(m_height)}, pos = {float(m_width) / 2, float(m_height) / 2};
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds(item, &b);
	obs_sceneitem_set_pos(item, &pos);
	refreshInput(m_shots[shot]);
	emit sceneChanged(shot);
	emit layoutChanged();
	return item;
}

obs_data_array_t *Studio::saveFilters(obs_source_t *src)
{
	obs_data_array_t *arr = obs_data_array_create();
	obs_source_enum_filters(
		src,
		[](obs_source_t *, obs_source_t *f, void *p) {
			obs_data_t *d = obs_save_source(f);
			obs_data_array_push_back(static_cast<obs_data_array_t *>(p), d);
			obs_data_release(d);
		},
		arr);
	return arr;
}

void Studio::loadFilters(obs_source_t *src, obs_data_array_t *arr)
{
	for (size_t i = 0; arr && i < obs_data_array_count(arr); ++i) {
		obs_data_t *d = obs_data_array_item(arr, i);
		if (obs_source_t *f = obs_load_private_source(d)) {
			obs_source_filter_add(src, f);
			obs_source_release(f);
		}
		obs_data_release(d);
	}
}


void Studio::setSceneState(int shot, const QJsonArray &items)
{
	if (shot < 0 || shot >= m_shots.size())
		return;
	Shot &s = m_shots[shot];
	s.layout.kind = "libre";
	for (obs_sceneitem_t *it : itemsOf(s.scene))
		obs_sceneitem_remove(it);
	for (const QJsonValue &v : items) {
		const QJsonObject o = v.toObject();
		obs_source_t *src = findInput(m_library, o["source"].toString());
		if (o.contains("scene")) {
			src = nullptr;
			for (int k = 0; k < m_shots.size(); ++k)
				if (m_shots[k].name == o["scene"].toString() && k != shot &&
				    !sceneHas(m_shots[k].scene, obs_scene_get_source(s.scene), 0))
					src = obs_scene_get_source(m_shots[k].scene);
		}
		if (!src)
			continue;
		obs_source_t *frameSrc = nullptr;
		if (o.contains("cadre")) {
			obs_data_t *d = obs_data_create_from_json(
				QJsonDocument(o["cadre"].toObject()).toJson(QJsonDocument::Compact).constData());
			frameSrc = frame::create(src, d);
			obs_data_release(d);
		}
		obs_sceneitem_t *it = obs_scene_add(s.scene, frameSrc ? frameSrc : src);
		if (frameSrc)
			obs_source_release(frameSrc);
		if (!it)
			continue;
		vec2 pos = {float(o["x"].toDouble()), float(o["y"].toDouble())};
		vec2 sc = {float(o["sx"].toDouble(1)), float(o["sy"].toDouble(1))};
		vec2 b = {float(o["bw"].toDouble()), float(o["bh"].toDouble())};
		obs_sceneitem_set_alignment(it, uint32_t(o["align"].toInt()));
		obs_sceneitem_set_bounds_type(it, obs_bounds_type(o["bt"].toInt()));
		obs_sceneitem_set_bounds_alignment(it, uint32_t(o["balign"].toInt()));
		obs_sceneitem_set_bounds(it, &b);
		obs_sceneitem_set_scale(it, &sc);
		obs_sceneitem_set_rot(it, float(o["rot"].toDouble()));
		obs_sceneitem_set_pos(it, &pos);
		const QJsonArray c = o["crop"].toArray();
		obs_sceneitem_crop crop = {c.at(0).toInt(), c.at(1).toInt(), c.at(2).toInt(), c.at(3).toInt()};
		obs_sceneitem_set_crop(it, &crop);
		obs_sceneitem_set_visible(it, o["visible"].toBool(true));
		obs_sceneitem_set_locked(it, o["locked"].toBool(false));
	}
	refreshInput(s);
	emit sceneChanged(shot);
	emit layoutChanged();
}

void Studio::sceneEdited(int shot)
{
	if (shot < 0 || shot >= m_shots.size())
		return;
	refreshInput(m_shots[shot]);
	emit sceneChanged(shot);
	emit layoutChanged();
}

int Studio::duplicateScene(int shot)
{
	if (shot < 0 || shot >= m_shots.size())
		return -1;
	makeFree(shot);
	const Shot &from = m_shots[shot];
	const QJsonArray state = sceneState(shot);
	const int i = addScene(from.name + T(" (copie)"), from.group);
	m_shots[i].transition = m_shots[shot].transition;
	m_shots[i].transitionMs = m_shots[shot].transitionMs;
	setSceneState(i, state);
	return i;
}

obs_sceneitem_t *Studio::replaceItemSource(int shot, obs_sceneitem_t *item, obs_source_t *src)
{
	if (shot < 0 || shot >= m_shots.size() || !item || !src)
		return nullptr;
	Shot &s = m_shots[shot];
	const auto list = itemsOf(s.scene);
	const int at = int(list.indexOf(item));
	if (at < 0)
		return nullptr;
	obs_sceneitem_t *n = obs_scene_add(s.scene, src);
	if (!n)
		return nullptr;
	vec2 pos, sc, b;
	obs_sceneitem_get_pos(item, &pos);
	obs_sceneitem_get_scale(item, &sc);
	obs_sceneitem_get_bounds(item, &b);
	obs_sceneitem_crop c;
	obs_sceneitem_get_crop(item, &c);
	obs_sceneitem_set_alignment(n, obs_sceneitem_get_alignment(item));
	obs_sceneitem_set_bounds_type(n, obs_sceneitem_get_bounds_type(item));
	obs_sceneitem_set_bounds_alignment(n, obs_sceneitem_get_bounds_alignment(item));
	obs_sceneitem_set_bounds(n, &b);
	obs_sceneitem_set_scale(n, &sc);
	obs_sceneitem_set_rot(n, obs_sceneitem_get_rot(item));
	obs_sceneitem_set_pos(n, &pos);
	obs_sceneitem_set_crop(n, &c);
	obs_sceneitem_set_visible(n, obs_sceneitem_visible(item));
	obs_sceneitem_set_locked(n, obs_sceneitem_locked(item));
	obs_sceneitem_remove(item);
	obs_sceneitem_set_order_position(n, at);
	refreshInput(s);
	emit sceneChanged(shot);
	return n;
}
