#include "studio.h"
#include <QMetaObject>
#include <algorithm>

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
}

Studio::~Studio()
{
	obs_set_output_source(0, nullptr);
	signal_handler_disconnect(obs_source_get_signal_handler(m_transition), "transition_stop",
				  &Studio::onTransitionStop, this);
	obs_source_release(m_transition);
	for (Shot &s : m_shots)
		obs_scene_release(s.scene);
}

int Studio::addShot(const QString &name, const QString &subtitle, const QString &group,
		    obs_source_t *input)
{
	Shot s{name, subtitle, group, obs_scene_create_private(name.toUtf8().constData()), input};
	if (input) {
		obs_sceneitem_t *item = obs_scene_add(s.scene, input);
		vec2 bounds = {float(m_width), float(m_height)};
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
		obs_sceneitem_set_bounds(item, &bounds);
	}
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
	for (int i = 0; i < count; ++i) {
		const auto &n = kTestNames[i % 8];
		const QString name = i < 8 ? QString::fromUtf8(n[0]) : QString("Caméra %1").arg(i + 1);
		obs_data_t *d = obs_data_create();
		obs_source_t *src;
		if (!media.isEmpty()) {
			obs_data_set_string(d, "local_file", media.toUtf8().constData());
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
				  shotSource(m_preview)))
		cut();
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
	}
	obs_transition_set_manual_time(m_transition, float(t));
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
	// "Ruban" (the StudioSpace ribbon stinger) and "Zoom" arrive with the
	// transitions editor; until then Ruban uses a wipe.
	return {{"wipe_transition", "Ruban"},
		{"fade_transition", "Fondu"},
		{"slide_transition", "Glissé"},
		{"swipe_transition", "Balayage"}};
}

void Studio::setTransition(const QString &id)
{
	if (id == m_transitionId || inTransition())
		return;
	obs_source_t *next = obs_source_create_private(id.toUtf8().constData(), "Transition", nullptr);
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

void Studio::addMarker(Marker::Kind kind)
{
	Marker m{kind, m_session.elapsed(),
		 m_program >= 0 ? m_shots[m_program].name : QString()};
	m_markers.push_back(m);
	emit markerAdded(m);
}
