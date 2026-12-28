#include "framesource.h"
#include <graphics/graphics.h>
#include <graphics/image-file.h>
#include <graphics/vec4.h>
#include <util/bmem.h>
#include <cstring>
#include <mutex>
#include <string>

namespace frame {

static const char *kEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d mask_image;
uniform float2 size;        // element size in pixels
uniform int    shape;       // 0 rectangle, 1 rounded, 2 ellipse
uniform float  radius;      // rounded corners, pixels
uniform float  border;      // pixels
uniform float4 border_color;
uniform float  opacity;
uniform int    has_mask;
uniform int    mask_invert;
uniform int    mask_alpha;  // 1 = the picture's transparency, 0 = its brightness

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertData {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertData VSDefault(VertData v_in)
{
	VertData vert_out;
	vert_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = v_in.uv;
	return vert_out;
}

// Signed distance to the shape's edge, in pixels (negative inside).
float edge(float2 uv)
{
	float2 h = size * 0.5;
	float2 p = uv * size - h;
	if (shape == 2) {
		float2 q = p / max(h, float2(1.0, 1.0));
		return (length(q) - 1.0) * min(h.x, h.y);
	}
	float r = shape == 1 ? min(radius, min(h.x, h.y)) : 0.0;
	float2 q = abs(p) - h + float2(r, r);
	return length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
}

float4 PSFrame(VertData v_in) : TARGET
{
	float4 px = image.Sample(def_sampler, v_in.uv); // premultiplied
	float d = edge(v_in.uv);
	float inside = 1.0 - smoothstep(-0.75, 0.75, d);
	if (border > 0.0) {
		float b = smoothstep(-border - 0.75, -border + 0.75, d);
		float4 bc = float4(border_color.rgb * border_color.a, border_color.a);
		px = lerp(px, bc, b);
	}
	float a = inside * opacity;
	if (has_mask != 0) {
		float4 m = mask_image.Sample(def_sampler, v_in.uv);
		float k = mask_alpha != 0 ? m.a : dot(m.rgb, float3(0.2126, 0.7152, 0.0722));
		a *= mask_invert != 0 ? 1.0 - k : k;
	}
	return px * a;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSFrame(v_in);
	}
}
)";

struct Data {
	obs_source_t *context = nullptr;
	obs_source_t *child = nullptr; // strong reference
	std::mutex lock;
	gs_effect_t *effect = nullptr;
	gs_texrender_t *texrender = nullptr;
	gs_image_file_t mask = {};
	bool maskLoaded = false;
	std::string maskPath;
	int shape = 0;
	float radius = 0, border = 0, opacity = 1;
	vec4 borderColor = {};
	bool maskInvert = false, maskAlpha = false;
};

static const char *name(void *) { return "StudioSpace · Cadre"; }

static void setChild(Data *d, obs_source_t *child)
{
	if (child == d->context)
		return;
	std::lock_guard<std::mutex> g(d->lock);
	if (child == d->child)
		return;
	obs_source_t *old = d->child;
	d->child = child ? obs_source_get_ref(child) : nullptr;
	if (old)
		obs_source_release(old);
}

static void update(void *data, obs_data_t *s)
{
	auto *d = static_cast<Data *>(data);
	if (const char *n = obs_data_get_string(s, "child"); n && *n) {
		obs_source_t *c = obs_get_source_by_name(n);
		if (c) {
			setChild(d, c);
			obs_source_release(c);
		}
	}
	d->shape = int(obs_data_get_int(s, "shape"));
	d->radius = float(obs_data_get_double(s, "radius"));
	d->border = float(obs_data_get_double(s, "border"));
	d->opacity = float(obs_data_get_double(s, "opacity"));
	vec4_from_rgba(&d->borderColor, uint32_t(obs_data_get_int(s, "border_color")));
	d->maskInvert = obs_data_get_bool(s, "mask_invert");
	d->maskAlpha = obs_data_get_bool(s, "mask_alpha");
	const std::string path = obs_data_get_string(s, "mask_file");
	if (path != d->maskPath) {
		d->maskPath = path;
		obs_enter_graphics();
		gs_image_file_free(&d->mask);
		obs_leave_graphics();
		d->maskLoaded = false;
		if (!path.empty()) {
			gs_image_file_init(&d->mask, path.c_str());
			obs_enter_graphics();
			gs_image_file_init_texture(&d->mask);
			obs_leave_graphics();
			d->maskLoaded = d->mask.loaded;
		}
	}
}

static void defaults(obs_data_t *s)
{
	obs_data_set_default_int(s, "shape", 0);
	obs_data_set_default_double(s, "radius", 40.0);
	obs_data_set_default_double(s, "border", 0.0);
	obs_data_set_default_int(s, "border_color", 0xFFFFFFFF);
	obs_data_set_default_double(s, "opacity", 1.0);
}

static void *create_(obs_data_t *settings, obs_source_t *context)
{
	auto *d = new Data;
	d->context = context;
	char *errors = nullptr;
	obs_enter_graphics();
	d->effect = gs_effect_create(kEffect, "studiospace_cadre.effect", &errors);
	d->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	obs_leave_graphics();
	if (!d->effect)
		blog(LOG_ERROR, "[StudioSpace] cadre effect failed: %s", errors ? errors : "?");
	bfree(errors);
	update(d, settings);
	return d;
}

static void destroy(void *data)
{
	auto *d = static_cast<Data *>(data);
	obs_enter_graphics();
	gs_effect_destroy(d->effect);
	gs_texrender_destroy(d->texrender);
	gs_image_file_free(&d->mask);
	obs_leave_graphics();
	if (d->child)
		obs_source_release(d->child);
	delete d;
}

static obs_source_t *childRef(Data *d)
{
	std::lock_guard<std::mutex> g(d->lock);
	return d->child ? obs_source_get_ref(d->child) : nullptr;
}

static uint32_t width(void *data)
{
	obs_source_t *c = childRef(static_cast<Data *>(data));
	const uint32_t w = c ? obs_source_get_width(c) : 0;
	obs_source_release(c);
	return w;
}

static uint32_t height(void *data)
{
	obs_source_t *c = childRef(static_cast<Data *>(data));
	const uint32_t h = c ? obs_source_get_height(c) : 0;
	obs_source_release(c);
	return h;
}

static void render(void *data, gs_effect_t *)
{
	auto *d = static_cast<Data *>(data);
	obs_source_t *c = childRef(d);
	if (!c)
		return;
	const uint32_t w = obs_source_get_width(c), h = obs_source_get_height(c);
	if (!w || !h || !d->effect) {
		obs_source_release(c);
		return;
	}
	gs_texrender_reset(d->texrender);
	if (gs_texrender_begin(d->texrender, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(c);
		gs_blend_state_pop();
		gs_texrender_end(d->texrender);
	}
	obs_source_release(c);
	gs_texture_t *tex = gs_texrender_get_texture(d->texrender);
	if (!tex)
		return;
	auto p = [d](const char *n) { return gs_effect_get_param_by_name(d->effect, n); };
	gs_effect_set_texture(p("image"), tex);
	vec2 sz;
	vec2_set(&sz, float(w), float(h));
	gs_effect_set_vec2(p("size"), &sz);
	gs_effect_set_int(p("shape"), d->shape);
	gs_effect_set_float(p("radius"), d->radius);
	gs_effect_set_float(p("border"), d->border);
	gs_effect_set_vec4(p("border_color"), &d->borderColor);
	gs_effect_set_float(p("opacity"), d->opacity);
	const bool mask = d->maskLoaded && d->mask.texture;
	gs_effect_set_int(p("has_mask"), mask ? 1 : 0);
	gs_effect_set_texture(p("mask_image"), mask ? d->mask.texture : tex);
	gs_effect_set_int(p("mask_invert"), d->maskInvert ? 1 : 0);
	gs_effect_set_int(p("mask_alpha"), d->maskAlpha ? 1 : 0);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	while (gs_effect_loop(d->effect, "Draw"))
		gs_draw_sprite(tex, 0, w, h);
	gs_blend_state_pop();
}

static void enumSources(void *data, obs_source_enum_proc_t cb, void *param)
{
	obs_source_t *c = childRef(static_cast<Data *>(data));
	if (c) {
		cb(static_cast<Data *>(data)->context, c, param);
		obs_source_release(c);
	}
}

void registerSource()
{
	static obs_source_info info = {};
	info.id = kId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = name;
	info.create = create_;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = defaults;
	info.get_width = width;
	info.get_height = height;
	info.video_render = render;
	info.enum_active_sources = enumSources;
	info.enum_all_sources = enumSources;
	obs_register_source(&info);
}

bool isFrame(obs_source_t *source)
{
	return source && strcmp(obs_source_get_id(source), kId) == 0;
}

obs_source_t *create(obs_source_t *child, obs_data_t *settings)
{
	obs_data_t *s = obs_data_create();
	if (settings)
		obs_data_apply(s, settings);
	obs_data_set_string(s, "child", obs_source_get_name(child));
	obs_source_t *f = obs_source_create_private(kId, "Cadre", s);
	obs_data_release(s);
	if (f)
		setChild(static_cast<Data *>(obs_obj_get_data(f)), child);
	return f;
}

obs_source_t *childOf(obs_source_t *source)
{
	if (!isFrame(source))
		return source;
	auto *d = static_cast<Data *>(obs_obj_get_data(source));
	if (!d)
		return source;
	std::lock_guard<std::mutex> g(d->lock);
	return d->child ? d->child : source;
}

} // namespace frame
