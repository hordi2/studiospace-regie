#include "vertical.h"
#include "habillage.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace {

// A source that draws whatever is on the program (output channel 0) right
// now, so the vertical picture follows cuts and transitions by itself.
struct Mirror {
	uint32_t w, h;
};

const char *mirrorName(void *) { return "Programme (miroir)"; }

void *mirrorCreate(obs_data_t *settings, obs_source_t *)
{
	auto *m = new Mirror;
	m->w = uint32_t(obs_data_get_int(settings, "width"));
	m->h = uint32_t(obs_data_get_int(settings, "height"));
	return m;
}

void mirrorDestroy(void *data) { delete static_cast<Mirror *>(data); }
uint32_t mirrorWidth(void *data) { return static_cast<Mirror *>(data)->w; }
uint32_t mirrorHeight(void *data) { return static_cast<Mirror *>(data)->h; }

void mirrorRender(void *, gs_effect_t *)
{
	obs_source_t *program = obs_get_output_source(0);
	if (!program)
		return;
	obs_source_video_render(program);
	obs_source_release(program);
}

} // namespace

void Vertical::registerSource()
{
	static obs_source_info info = {};
	info.id = "studiospace_program_mirror";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = mirrorName;
	info.create = mirrorCreate;
	info.destroy = mirrorDestroy;
	info.get_width = mirrorWidth;
	info.get_height = mirrorHeight;
	info.video_render = mirrorRender;
	obs_register_source(&info);
}

Vertical::Vertical(uint32_t programWidth, uint32_t programHeight, Habillage *habillage, QObject *parent, int ratioW,
		   int ratioH)
	: QObject(parent), m_pw(programWidth), m_ph(programHeight), m_habillage(habillage)
{
	if (ratioW * 16 == ratioH * 9) {
		// 1080p program → 1080×1920 vertical: the tall side is the program's width.
		m_h = (m_pw + 1) & ~1u;
		m_w = ((m_h * 9 / 16) + 1) & ~1u;
	} else if (ratioW > ratioH) {
		// 4:3: as tall as the program, 1080p program → 1440×1080.
		m_h = (m_ph + 1) & ~1u;
		m_w = ((m_h * uint32_t(ratioW) / uint32_t(ratioH)) + 1) & ~1u;
	} else {
		// Square and 4:5 (feed posts): as wide as the program is tall,
		// 1080p program → 1080×1080 or 1080×1350.
		m_w = (m_ph + 1) & ~1u;
		m_h = ((m_w * uint32_t(ratioH) / uint32_t(ratioW)) + 1) & ~1u;
	}

	m_scene = obs_scene_create_private(QString("StudioSpace %1:%2").arg(ratioW).arg(ratioH).toUtf8().constData());
	obs_data_t *s = obs_data_create();
	obs_data_set_int(s, "width", m_pw);
	obs_data_set_int(s, "height", m_ph);
	obs_source_t *mirror = obs_source_create_private("studiospace_program_mirror", "Programme vertical", s);
	obs_data_release(s);
	if (mirror) {
		m_programItem = obs_scene_add(m_scene, mirror);
		obs_source_release(mirror);
	}
	if (obs_source_t *gfx = m_habillage->verticalSource(QSize(int(m_w), int(m_h))))
		obs_scene_add(m_scene, gfx);
	place();
}

Vertical *Vertical::sibling(int ratioW, int ratioH, QObject *parent) const
{
	auto *v = new Vertical(m_pw, m_ph, m_habillage, parent, ratioW, ratioH);
	v->setFraming(m_framing);
	return v;
}

Vertical::~Vertical()
{
	setEnabled(false);
	obs_scene_release(m_scene);
}

void Vertical::place()
{
	if (!m_programItem)
		return;
	// Fill the tall picture: the program is scaled to its height and the
	// sides are cut, keeping the part chosen with the framing.
	const float scale = float(m_h) / float(m_ph);
	const float scaledW = float(m_pw) * scale;
	vec2 sc, pos;
	vec2_set(&sc, scale, scale);
	vec2_set(&pos, -float(m_framing) * (scaledW - float(m_w)), 0);
	obs_sceneitem_set_scale(m_programItem, &sc);
	obs_sceneitem_set_pos(m_programItem, &pos);
	// Lanczos (sharpest) when the vertical picture goes out; plain bilinear while it is only
	// watched on the régie's phone screen, much lighter for the graphics card.
	obs_sceneitem_set_scale_filter(m_programItem, m_view ? OBS_SCALE_LANCZOS : OBS_SCALE_BILINEAR);
}

void Vertical::setFraming(double x)
{
	m_framing = std::clamp(x, 0.0, 1.0);
	place();
	emit changed();
}

void Vertical::setEnabled(bool on)
{
	if (on == enabled())
		return;
	if (on) {
		obs_video_info main = {};
		if (!obs_get_video_info(&main))
			return;
		obs_video_info ovi = main;
		ovi.base_width = ovi.output_width = m_w;
		ovi.base_height = ovi.output_height = m_h;
		// Always SDR: TikTok, Reels and Shorts take H.264 only.
		ovi.output_format = VIDEO_FORMAT_NV12;
		ovi.colorspace = VIDEO_CS_709;
		ovi.range = VIDEO_RANGE_PARTIAL;
		m_view = obs_view_create();
		obs_view_set_source(m_view, 0, obs_scene_get_source(m_scene));
		m_video = obs_view_add2(m_view, &ovi);
		if (!m_video) {
			obs_view_destroy(m_view);
			m_view = nullptr;
			return;
		}
		m_habillage->setVerticalActive(QSize(int(m_w), int(m_h)), true);
		place();
	} else {
		m_habillage->setVerticalActive(QSize(int(m_w), int(m_h)), false);
		obs_view_remove(m_view);
		obs_view_set_source(m_view, 0, nullptr);
		obs_view_destroy(m_view);
		m_view = nullptr;
		m_video = nullptr;
		place();
	}
	emit changed();
}

bool Vertical::save(const QString &path) const
{
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(QJsonObject{{"version", 1}, {"actif", enabled()}, {"cadrage", m_framing}}).toJson());
	return true;
}

bool Vertical::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
	setFraming(o["cadrage"].toDouble(0.5));
	setEnabled(o["actif"].toBool(false));
	return true;
}
