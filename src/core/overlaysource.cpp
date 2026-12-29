#include "overlaysource.h"
#include <atomic>
#include <util/platform.h>
#include <graphics/graphics.h>
#include <util/bmem.h>
#include <cstring>
#include <mutex>
#include <vector>

namespace overlay_source {

struct Data {
	obs_source_t *source;
	uint32_t width, height;
	gs_texture_t *texture = nullptr;
	std::mutex lock;
	QImage pending; // ARGB32 premultiplied = BGRA in memory, canvas size
	bool dirty = false;
	std::atomic<uint64_t> lastDraw{0}; // os_gettime_ns of the last render
	bool empty = true;
};

static const char *getName(void *) { return "Habillage StudioSpace"; }

static void *createData(obs_data_t *settings, obs_source_t *source)
{
	auto *d = new Data;
	d->source = source;
	d->width = uint32_t(obs_data_get_int(settings, "width"));
	d->height = uint32_t(obs_data_get_int(settings, "height"));
	return d;
}

static void destroy(void *data)
{
	auto *d = static_cast<Data *>(data);
	obs_enter_graphics();
	gs_texture_destroy(d->texture);
	obs_leave_graphics();
	delete d;
}

static uint32_t width(void *data) { return static_cast<Data *>(data)->width; }
static uint32_t height(void *data) { return static_cast<Data *>(data)->height; }

static void render(void *data, gs_effect_t *)
{
	auto *d = static_cast<Data *>(data);
	{
		std::lock_guard<std::mutex> g(d->lock);
		if (d->dirty) {
			const uint8_t *bits = d->pending.constBits();
			if (!d->texture)
				d->texture = gs_texture_create(d->width, d->height, GS_BGRA, 1, &bits, GS_DYNAMIC);
			else
				gs_texture_set_image(d->texture, bits, uint32_t(d->pending.bytesPerLine()), false);
			d->dirty = false;
			d->pending = QImage(); // hands the pixels back to the painter
		}
	}
	d->lastDraw = os_gettime_ns();
	if (!d->texture || d->empty)
		return;
	// Qt draws premultiplied alpha: blend with ONE / INV_SRC_ALPHA.
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *image = gs_effect_get_param_by_name(effect, "image");
	gs_effect_set_texture(image, d->texture);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(d->texture, 0, d->width, d->height);
	gs_blend_state_pop();
}

void registerSource()
{
	static obs_source_info info = {};
	info.id = "studiospace_overlay";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = getName;
	info.create = createData;
	info.destroy = destroy;
	info.get_width = width;
	info.get_height = height;
	info.video_render = render;
	obs_register_source(&info);
}

obs_source_t *create(const char *name, uint32_t w, uint32_t h)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_int(s, "width", w);
	obs_data_set_int(s, "height", h);
	obs_source_t *src = obs_source_create_private("studiospace_overlay", name, s);
	obs_data_release(s);
	return src;
}

void setImage(obs_source_t *source, const QImage &image)
{
	if (!source)
		return;
	auto *d = static_cast<Data *>(obs_obj_get_data(source));
	if (!d)
		return;
	QImage img = image.format() == QImage::Format_ARGB32_Premultiplied
			     ? image
			     : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	if (uint32_t(img.width()) != d->width || uint32_t(img.height()) != d->height)
		img = img.scaled(int(d->width), int(d->height));
	// ARGB32 in memory on little-endian is B, G, R, A: exactly GS_BGRA.
	std::lock_guard<std::mutex> g(d->lock);
	d->pending = img;
	d->dirty = true;
	d->empty = false;
}

bool drawnRecently(obs_source_t *source, int ms)
{
	if (!source)
		return false;
	auto *d = static_cast<Data *>(obs_obj_get_data(source));
	return d && os_gettime_ns() - d->lastDraw < uint64_t(ms) * 1000000ULL;
}

} // namespace overlay_source
