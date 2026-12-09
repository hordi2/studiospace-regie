#include "studio.h"
#include "undo.h"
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
}

int Studio::addShot(const QString &name, const QString &subtitle, const QString &group,
		    obs_source_t *input)
{
	Shot s{name, subtitle, group, obs_scene_create_private(name.toUtf8().constData()), input};
	if (input)
		obs_scene_add(s.scene, input);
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
	m_pendingProgram = m_preview;
	if (!obs_transition_start(m_transition, OBS_TRANSITION_MODE_AUTO, uint32_t(m_durationMs),
				  shotSource(m_preview))) {
		m_pendingProgram = -1;
		cut();
		return;
	}
	if (m_insert) {
		m_insert = false;
		emit insertChanged(false);
	}
	emit programStarting(m_preview, m_transitionId, m_durationMs);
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

void Studio::setTransition(const QString &id)
{
	if ((id == m_transitionId && id != kStinger) || inTransition())
		return;
	obs_data_t *settings = nullptr;
	if (id == kStinger) {
		if (m_stingerFile.isEmpty())
			return;
		settings = obs_data_create();
		obs_data_set_string(settings, "path", m_stingerFile.toUtf8().constData());
		obs_data_set_int(settings, "tp_type", 0); // cut point given in time
		obs_data_set_int(settings, "transition_point", m_stingerPointMs);
		obs_data_set_bool(settings, "hw_decode", true);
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
	m_transitionId = id;
	emit transitionChanged();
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
		if (in)
			obs_scene_add(s.scene, in);
	applyLayout(s, true);
	return insertShot(s);
}

// ---------------------------------------------------------------------------
// Project file (version 2): the inputs once, then each shot with its scene.

bool Studio::save(const QString &path) const
{
	obs_data_t *root = obs_data_create();
	obs_data_set_int(root, "version", 2);
	obs_data_array_t *sources = obs_data_array_create();
	QVector<obs_source_t *> saved;
	obs_data_array_t *arr = obs_data_array_create();
	for (const Shot &s : m_shots) {
		for (obs_sceneitem_t *item : itemsOf(s.scene)) {
			obs_source_t *src = obs_sceneitem_get_source(item);
			if (saved.contains(src))
				continue;
			saved.push_back(src);
			obs_data_t *d = obs_save_source(src);
			obs_data_array_push_back(sources, d);
			obs_data_release(d);
		}
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "name", s.name.toUtf8().constData());
		obs_data_set_string(item, "subtitle", s.subtitle.toUtf8().constData());
		obs_data_set_string(item, "group", s.group.toUtf8().constData());
		obs_data_set_string(item, "layout", s.layout.kind.toUtf8().constData());
		obs_data_set_double(item, "zoom", s.layout.zoom);
		obs_data_set_double(item, "cx", s.layout.cx);
		obs_data_set_double(item, "cy", s.layout.cy);
		obs_data_array_t *names = obs_data_array_create();
		for (obs_sceneitem_t *it : itemsOf(s.scene)) {
			obs_data_t *n = obs_data_create();
			obs_data_set_string(n, "source", obs_source_get_name(obs_sceneitem_get_source(it)));
			obs_data_array_push_back(names, n);
			obs_data_release(n);
		}
		obs_data_set_array(item, "inputs", names);
		obs_data_array_release(names);
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(root, "sources", sources);
	obs_data_set_array(root, "shots", arr);
	obs_data_set_int(root, "program", m_program);
	obs_data_set_int(root, "preview", m_preview);
	obs_data_set_string(root, "transition", m_transitionId.toUtf8().constData());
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
		if (obs_source_t *src = obs_load_source(d))
			loaded.push_back(src);
		obs_data_release(d);
	}
	obs_data_array_release(sources);
	auto byName = [&loaded](const char *name) -> obs_source_t * {
		for (obs_source_t *s : loaded)
			if (strcmp(obs_source_get_name(s), name) == 0)
				return s;
		return nullptr;
	};

	obs_data_array_t *arr = obs_data_get_array(root, "shots");
	for (size_t i = 0; i < obs_data_array_count(arr); ++i) {
		obs_data_t *item = obs_data_array_item(arr, i);
		const QString name = QString::fromUtf8(obs_data_get_string(item, "name"));
		Shot s{name, QString::fromUtf8(obs_data_get_string(item, "subtitle")),
		       QString::fromUtf8(obs_data_get_string(item, "group")),
		       obs_scene_create_private(name.toUtf8().constData()), nullptr};
		if (obs_data_t *old = obs_data_get_obj(item, "input")) {
			// Version 1 file: one input stored inside the shot.
			if (obs_source_t *src = obs_load_source(old)) {
				loaded.push_back(src);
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
		applyLayout(s, true);
		insertShot(s);
		obs_data_release(item);
	}
	obs_data_array_release(arr);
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

static bool sceneHas(obs_scene_t *scene, obs_source_t *input, int depth = 0)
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
			obs_source_t *src = obs_sceneitem_get_source(item);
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
	return s.input == input || sceneHas(s.scene, input);
}

bool Studio::shotShows(int shot, obs_source_t *input) const
{
	if (!input || shot < 0 || shot >= m_shots.size())
		return false;
	return m_shots[shot].input == input || sceneHas(m_shots[shot].scene, input);
}
