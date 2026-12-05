#include "transitions.h"
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/bmem.h>

namespace transitions {

enum Style { Ruban = 0, Zoom = 1 };

// OBS effect language: compiled to GLSL on Mac/Linux and HLSL on Windows.
static const char *kEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d tex_a;
uniform texture2d tex_b;
uniform float progress;
uniform float aspect;

sampler_state textureSampler {
	Filter    = Linear;
	AddressU  = Clamp;
	AddressV  = Clamp;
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

float ease(float t)
{
	return t < 0.5 ? 4.0 * t * t * t : 1.0 - pow(-2.0 * t + 2.0, 3.0) / 2.0;
}

float4 PSRuban(VertData v_in) : TARGET
{
	float2 uv = v_in.uv;
	// Ribbon front: a soft wave, slightly slanted, like the StudioSpace ribbon.
	float front = uv.x * aspect + 0.10 * aspect * sin(uv.y * 5.2 + 0.8) + 0.18 * aspect * (uv.y - 0.5);
	float width = 0.34 * aspect;
	float travel = ease(progress) * (1.0 + 0.6) * aspect + width - 0.3 * aspect;
	float d = travel - front;
	float aa = 0.004 * aspect;

	float4 a = tex_a.Sample(textureSampler, uv);
	float4 b = tex_b.Sample(textureSampler, uv);
	// Charter colours, converted to linear light (the frame buffer is sRGB).
	float4 blue  = float4(pow(float3(0.102, 0.357, 1.0), float3(2.2, 2.2, 2.2)), 1.0);   // #1A5BFF
	float4 sky   = float4(pow(float3(0.494, 0.651, 1.0), float3(2.2, 2.2, 2.2)), 1.0);   // #7EA6FF
	float4 night = float4(pow(float3(0.051, 0.094, 0.275), float3(2.2, 2.2, 2.2)), 1.0); // #0D1846

	// From the front backwards: blue band, sky stripe, night stripe, then shot B.
	float4 band = lerp(blue, sky, smoothstep(0.62 * width - aa, 0.62 * width + aa, d));
	band = lerp(band, night, smoothstep(0.78 * width - aa, 0.78 * width + aa, d));
	float4 behind = lerp(band, b, smoothstep(width - aa, width + aa, d));
	return lerp(a, behind, smoothstep(-aa, aa, d));
}

float4 PSZoom(VertData v_in) : TARGET
{
	float2 c = float2(0.5, 0.5);
	float t = progress;
	// First half: A zooms in. Second half: B arrives from a zoom and settles.
	float za = 1.0 + 0.55 * ease(saturate(t * 1.6));
	float zb = 1.0 + 0.55 * (1.0 - ease(saturate((t - 0.375) * 1.6)));
	float4 a = tex_a.Sample(textureSampler, c + (v_in.uv - c) / za);
	float4 b = tex_b.Sample(textureSampler, c + (v_in.uv - c) / zb);
	return lerp(a, b, smoothstep(0.42, 0.58, t));
}

technique Ruban
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSRuban(v_in);
	}
}

technique Zoom
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSZoom(v_in);
	}
}
)";

struct Data {
	obs_source_t *source;
	Style style;
	gs_effect_t *effect;
	gs_eparam_t *a, *b, *progress, *aspect;
};

static const char *nameRuban(void *) { return "Ruban StudioSpace"; }
static const char *nameZoom(void *) { return "Zoom StudioSpace"; }

static void *create(obs_data_t *, obs_source_t *source, Style style)
{
	auto *d = static_cast<Data *>(bzalloc(sizeof(Data)));
	d->source = source;
	d->style = style;
	char *errors = nullptr;
	obs_enter_graphics();
	d->effect = gs_effect_create(kEffect, "studiospace_transitions.effect", &errors);
	obs_leave_graphics();
	if (!d->effect) {
		blog(LOG_ERROR, "[StudioSpace] transition effect failed: %s", errors ? errors : "?");
		bfree(errors);
		bfree(d);
		return nullptr;
	}
	bfree(errors);
	d->a = gs_effect_get_param_by_name(d->effect, "tex_a");
	d->b = gs_effect_get_param_by_name(d->effect, "tex_b");
	d->progress = gs_effect_get_param_by_name(d->effect, "progress");
	d->aspect = gs_effect_get_param_by_name(d->effect, "aspect");
	return d;
}

static void *createRuban(obs_data_t *s, obs_source_t *src) { return create(s, src, Ruban); }
static void *createZoom(obs_data_t *s, obs_source_t *src) { return create(s, src, Zoom); }

static void destroy(void *data)
{
	auto *d = static_cast<Data *>(data);
	obs_enter_graphics();
	gs_effect_destroy(d->effect);
	obs_leave_graphics();
	bfree(d);
}

static void draw(void *data, gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
{
	auto *d = static_cast<Data *>(data);
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_effect_set_texture_srgb(d->a, a);
	gs_effect_set_texture_srgb(d->b, b);
	gs_effect_set_float(d->progress, t);
	gs_effect_set_float(d->aspect, cy ? float(cx) / float(cy) : 1.0f);
	const char *tech = d->style == Ruban ? "Ruban" : "Zoom";
	while (gs_effect_loop(d->effect, tech))
		gs_draw_sprite(nullptr, 0, cx, cy);
	gs_enable_framebuffer_srgb(previous);
}

static void videoRender(void *data, gs_effect_t *)
{
	auto *d = static_cast<Data *>(data);
	obs_transition_video_render(d->source, draw);
}

static float mixA(void *, float t) { return 1.0f - t; }
static float mixB(void *, float t) { return t; }

static bool audioRender(void *data, uint64_t *ts_out, struct obs_source_audio_mix *audio, uint32_t mixers,
			size_t channels, size_t sample_rate)
{
	auto *d = static_cast<Data *>(data);
	return obs_transition_audio_render(d->source, ts_out, audio, mixers, channels, sample_rate, mixA, mixB);
}

static enum gs_color_space colorSpace(void *data, size_t count, const enum gs_color_space *preferred)
{
	auto *d = static_cast<Data *>(data);
	return obs_transition_video_get_color_space(d->source);
	(void)count;
	(void)preferred;
}

void registerAll()
{
	static obs_source_info ruban = {};
	ruban.id = "studiospace_ruban";
	ruban.type = OBS_SOURCE_TYPE_TRANSITION;
	ruban.get_name = nameRuban;
	ruban.create = createRuban;
	ruban.destroy = destroy;
	ruban.video_render = videoRender;
	ruban.audio_render = audioRender;
	ruban.video_get_color_space = colorSpace;
	obs_register_source(&ruban);

	static obs_source_info zoom = ruban;
	zoom.id = "studiospace_zoom";
	zoom.get_name = nameZoom;
	zoom.create = createZoom;
	obs_register_source(&zoom);
}

} // namespace transitions
