#include "gradefilter.h"
#include "ui/i18n.h"
#include <obs-module.h>
#include <graphics/graphics.h>
#include <graphics/vec3.h>
#include <util/bmem.h>
#include <cmath>

namespace grade {

static const char *kEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;

uniform float3 match_gain; // camera match (per channel), applied first
uniform float3 match_lift;
uniform float exposure;
uniform float contrast;
uniform float highlights;
uniform float shadows;
uniform float whites;
uniform float blacks;
uniform float3 balance;   // temperature / tint as RGB gains
uniform float saturation;
uniform float vibrance;
uniform float hue;        // radians
uniform float3 lift;
uniform float3 gamma_rgb;
uniform float3 gain;
uniform float vignette;
uniform float vignette_size;
uniform float aspect;
uniform int   mask_shape; // 0 none, 1 rectangle, 2 ellipse
uniform float2 mask_center;
uniform float2 mask_half;
uniform float mask_round;
uniform float mask_feather;
uniform int   mask_invert;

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

float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 hueRotate(float3 c, float a)
{
	// Rotation around the grey axis.
	float s = sin(a), k = cos(a);
	float3 w = float3(0.57735, 0.57735, 0.57735);
	return c * k + cross(w, c) * s + w * dot(w, c) * (1.0 - k);
}

float maskAlpha(float2 uv)
{
	if (mask_shape == 0)
		return 1.0;
	// Work in a space where one unit is the same length on both axes.
	float2 p = (uv - mask_center) * float2(aspect, 1.0);
	float2 h = mask_half * float2(aspect, 1.0);
	float d;
	if (mask_shape == 2) {
		float2 q = p / max(h, float2(0.0001, 0.0001));
		d = (length(q) - 1.0) * min(h.x, h.y);
	} else {
		float r = mask_round * min(h.x, h.y);
		float2 q = abs(p) - h + float2(r, r);
		d = length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
	}
	float f = max(mask_feather, 0.0005);
	float a = 1.0 - smoothstep(-f, f, d);
	return mask_invert != 0 ? 1.0 - a : a;
}

float4 PSGrade(VertData v_in) : TARGET
{
	float4 px = image.Sample(def_sampler, v_in.uv);
	float alpha = px.a;
	float3 c = alpha > 0.0001 ? px.rgb / alpha : px.rgb;

	// Camera match: this camera made like the main one.
	c = c * match_gain + match_lift;

	// Light.
	c *= exp2(exposure);
	c *= balance;
	float l = luma(c);
	c += shadows * 0.35 * (1.0 - smoothstep(0.0, 0.55, l));
	c += highlights * 0.35 * smoothstep(0.45, 1.0, l);
	c = c - blacks * 0.12 * (1.0 - c);  // + = deeper blacks
	c = c + whites * 0.18 * c;          // + = brighter whites
	c = (c - 0.45) * (1.0 + contrast) + 0.45;

	// Colour wheels (lift / gamma / gain).
	c = max(c, float3(0.0, 0.0, 0.0));
	c = gain * (c + lift * (1.0 - c));
	c = pow(max(c, float3(0.0, 0.0, 0.0)), 1.0 / max(gamma_rgb, float3(0.05, 0.05, 0.05)));

	// Colour.
	c = hueRotate(c, hue);
	l = luma(c);
	float sat = max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
	float v = 1.0 + vibrance * (1.0 - saturate(sat * 1.5));
	c = lerp(float3(l, l, l), c, (1.0 + saturation) * v);

	// Vignette.
	if (vignette > 0.0) {
		float2 p = (v_in.uv - 0.5) * float2(aspect, 1.0);
		float r = length(p) / (0.5 * sqrt(aspect * aspect + 1.0));
		c *= 1.0 - vignette * smoothstep(vignette_size, 1.15, r);
	}

	c = saturate(c);
	alpha *= maskAlpha(v_in.uv);
	return float4(c * alpha, alpha);
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSGrade(v_in);
	}
}
)";

struct Data {
	obs_source_t *context;
	gs_effect_t *effect;
	gs_eparam_t *exposure, *contrast, *highlights, *shadows, *whites, *blacks, *balance, *saturation, *vibrance,
		*hue, *lift, *gammaRgb, *gain, *vignette, *vignetteSize, *aspect, *maskShape, *maskCenter, *maskHalf,
		*maskRound, *maskFeather, *maskInvert, *matchGain, *matchLift;
	// Values (updated from settings).
	float exposureV, contrastV, highlightsV, shadowsV, whitesV, blacksV, saturationV, vibranceV, hueV;
	vec3 balanceV, liftV, gammaV, gainV, matchGainV, matchLiftV;
	float vignetteV, vignetteSizeV;
	int maskShapeV, maskInvertV;
	float maskCx, maskCy, maskW, maskH, maskRoundV, maskFeatherV;
};

// A colour wheel: angle in degrees + strength (0..1) → an RGB offset.
static vec3 wheel(obs_data_t *s, const char *prefix)
{
	char key[64];
	snprintf(key, sizeof key, "%s_hue", prefix);
	const double h = obs_data_get_double(s, key) * M_PI / 180.0;
	snprintf(key, sizeof key, "%s_amount", prefix);
	const double a = obs_data_get_double(s, key);
	vec3 v;
	// Hue 0 = red, 120 = green, 240 = blue; centred on zero.
	vec3_set(&v, float(a * std::cos(h)), float(a * std::cos(h - 2.0944)), float(a * std::cos(h - 4.18879)));
	return v;
}

static void update(void *data, obs_data_t *s)
{
	auto *d = static_cast<Data *>(data);
	vec3_set(&d->matchGainV, float(obs_data_get_double(s, "match_gain_r")), float(obs_data_get_double(s, "match_gain_g")),
		 float(obs_data_get_double(s, "match_gain_b")));
	vec3_set(&d->matchLiftV, float(obs_data_get_double(s, "match_lift_r")), float(obs_data_get_double(s, "match_lift_g")),
		 float(obs_data_get_double(s, "match_lift_b")));
	d->exposureV = float(obs_data_get_double(s, "exposure"));
	d->contrastV = float(obs_data_get_double(s, "contrast"));
	d->highlightsV = float(obs_data_get_double(s, "highlights"));
	d->shadowsV = float(obs_data_get_double(s, "shadows"));
	d->whitesV = float(obs_data_get_double(s, "whites"));
	d->blacksV = float(obs_data_get_double(s, "blacks"));
	d->saturationV = float(obs_data_get_double(s, "saturation"));
	d->vibranceV = float(obs_data_get_double(s, "vibrance"));
	d->hueV = float(obs_data_get_double(s, "hue") * M_PI / 180.0);
	const float t = float(obs_data_get_double(s, "temperature")); // -1 cold … +1 warm
	const float g = float(obs_data_get_double(s, "tint"));        // -1 green … +1 magenta
	vec3_set(&d->balanceV, 1.0f + 0.25f * t + 0.05f * g, 1.0f - 0.18f * g, 1.0f - 0.25f * t + 0.05f * g);
	// Lift: offset in the shadows. Gamma: midtones. Gain: highlights. Each has a
	// colour wheel plus a level (master).
	vec3 lw = wheel(s, "lift"), gw = wheel(s, "gamma"), hw = wheel(s, "gain");
	const float ll = float(obs_data_get_double(s, "lift_level"));
	const float gl = float(obs_data_get_double(s, "gamma_level"));
	const float hl = float(obs_data_get_double(s, "gain_level"));
	vec3_set(&d->liftV, 0.25f * (lw.x + ll), 0.25f * (lw.y + ll), 0.25f * (lw.z + ll));
	vec3_set(&d->gammaV, 1.0f + 0.5f * (gw.x + gl), 1.0f + 0.5f * (gw.y + gl), 1.0f + 0.5f * (gw.z + gl));
	vec3_set(&d->gainV, 1.0f + 0.5f * (hw.x + hl), 1.0f + 0.5f * (hw.y + hl), 1.0f + 0.5f * (hw.z + hl));
	d->vignetteV = float(obs_data_get_double(s, "vignette"));
	d->vignetteSizeV = float(obs_data_get_double(s, "vignette_size"));
	d->maskShapeV = int(obs_data_get_int(s, "mask_shape"));
	d->maskInvertV = obs_data_get_bool(s, "mask_invert") ? 1 : 0;
	d->maskCx = float(obs_data_get_double(s, "mask_x"));
	d->maskCy = float(obs_data_get_double(s, "mask_y"));
	d->maskW = float(obs_data_get_double(s, "mask_w"));
	d->maskH = float(obs_data_get_double(s, "mask_h"));
	d->maskRoundV = float(obs_data_get_double(s, "mask_round"));
	d->maskFeatherV = float(obs_data_get_double(s, "mask_feather"));
}

static void defaults(obs_data_t *s)
{
	resetColor(s);
	for (const char *k : {"match_gain_r", "match_gain_g", "match_gain_b"})
		obs_data_set_default_double(s, k, 1.0);
	obs_data_set_default_int(s, "mask_shape", 0);
	obs_data_set_default_bool(s, "mask_invert", false);
	obs_data_set_default_double(s, "mask_x", 0.5);
	obs_data_set_default_double(s, "mask_y", 0.5);
	obs_data_set_default_double(s, "mask_w", 0.6);
	obs_data_set_default_double(s, "mask_h", 0.8);
	obs_data_set_default_double(s, "mask_round", 0.2);
	obs_data_set_default_double(s, "mask_feather", 0.02);
	obs_data_set_default_double(s, "vignette_size", 0.55);
}

static void *create(obs_data_t *settings, obs_source_t *context)
{
	auto *d = static_cast<Data *>(bzalloc(sizeof(Data)));
	d->context = context;
	char *errors = nullptr;
	obs_enter_graphics();
	d->effect = gs_effect_create(kEffect, "studiospace_grade.effect", &errors);
	obs_leave_graphics();
	if (!d->effect) {
		blog(LOG_ERROR, "[StudioSpace] grade effect failed: %s", errors ? errors : "?");
		bfree(errors);
		bfree(d);
		return nullptr;
	}
	bfree(errors);
	auto p = [d](const char *n) { return gs_effect_get_param_by_name(d->effect, n); };
	d->exposure = p("exposure");
	d->contrast = p("contrast");
	d->highlights = p("highlights");
	d->shadows = p("shadows");
	d->whites = p("whites");
	d->blacks = p("blacks");
	d->balance = p("balance");
	d->saturation = p("saturation");
	d->vibrance = p("vibrance");
	d->hue = p("hue");
	d->lift = p("lift");
	d->gammaRgb = p("gamma_rgb");
	d->gain = p("gain");
	d->vignette = p("vignette");
	d->vignetteSize = p("vignette_size");
	d->aspect = p("aspect");
	d->maskShape = p("mask_shape");
	d->maskCenter = p("mask_center");
	d->maskHalf = p("mask_half");
	d->maskRound = p("mask_round");
	d->maskFeather = p("mask_feather");
	d->maskInvert = p("mask_invert");
	d->matchGain = p("match_gain");
	d->matchLift = p("match_lift");
	update(d, settings);
	return d;
}

static void destroy(void *data)
{
	auto *d = static_cast<Data *>(data);
	obs_enter_graphics();
	gs_effect_destroy(d->effect);
	obs_leave_graphics();
	bfree(d);
}

static void render(void *data, gs_effect_t *)
{
	auto *d = static_cast<Data *>(data);
	obs_source_t *target = obs_filter_get_target(d->context);
	const uint32_t w = obs_source_get_base_width(target), h = obs_source_get_base_height(target);
	if (!obs_source_process_filter_begin(d->context, GS_RGBA, OBS_ALLOW_DIRECT_RENDERING))
		return;
	gs_effect_set_vec3(d->matchGain, &d->matchGainV);
	gs_effect_set_vec3(d->matchLift, &d->matchLiftV);
	gs_effect_set_float(d->exposure, d->exposureV);
	gs_effect_set_float(d->contrast, d->contrastV);
	gs_effect_set_float(d->highlights, d->highlightsV);
	gs_effect_set_float(d->shadows, d->shadowsV);
	gs_effect_set_float(d->whites, d->whitesV);
	gs_effect_set_float(d->blacks, d->blacksV);
	gs_effect_set_vec3(d->balance, &d->balanceV);
	gs_effect_set_float(d->saturation, d->saturationV);
	gs_effect_set_float(d->vibrance, d->vibranceV);
	gs_effect_set_float(d->hue, d->hueV);
	gs_effect_set_vec3(d->lift, &d->liftV);
	gs_effect_set_vec3(d->gammaRgb, &d->gammaV);
	gs_effect_set_vec3(d->gain, &d->gainV);
	gs_effect_set_float(d->vignette, d->vignetteV);
	gs_effect_set_float(d->vignetteSize, d->vignetteSizeV);
	gs_effect_set_float(d->aspect, h ? float(w) / float(h) : 1.0f);
	gs_effect_set_int(d->maskShape, d->maskShapeV);
	vec2 c, half;
	vec2_set(&c, d->maskCx, d->maskCy);
	vec2_set(&half, d->maskW * 0.5f, d->maskH * 0.5f);
	gs_effect_set_vec2(d->maskCenter, &c);
	gs_effect_set_vec2(d->maskHalf, &half);
	gs_effect_set_float(d->maskRound, d->maskRoundV);
	gs_effect_set_float(d->maskFeather, d->maskFeatherV);
	gs_effect_set_int(d->maskInvert, d->maskInvertV);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA); // the shader outputs premultiplied colour
	obs_source_process_filter_end(d->context, d->effect, 0, 0);
	gs_blend_state_pop();
}

static const char *name(void *) { return "StudioSpace · Étalonnage"; }

void registerFilter()
{
	static obs_source_info info = {};
	info.id = kId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = name;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = defaults;
	info.video_render = render;
	obs_register_source(&info);
}

void resetColor(obs_data_t *s)
{
	for (const char *k : {"exposure", "contrast", "highlights", "shadows", "whites", "blacks", "temperature", "tint",
			      "saturation", "vibrance", "hue", "lift_hue", "lift_amount", "lift_level", "gamma_hue",
			      "gamma_amount", "gamma_level", "gain_hue", "gain_amount", "gain_level", "vignette"})
		obs_data_set_double(s, k, 0.0);
	resetMatch(s);
}

void resetMatch(obs_data_t *s)
{
	for (const char *k : {"match_gain_r", "match_gain_g", "match_gain_b"})
		obs_data_set_double(s, k, 1.0);
	for (const char *k : {"match_lift_r", "match_lift_g", "match_lift_b"})
		obs_data_set_double(s, k, 0.0);
}

QVector<Look> looks()
{
	return {{"neutre", T("Neutre")},          {"chaud", T("Chaleureux")},     {"froid", T("Froid")},
		{"cinema", T("Cinéma")},          {"eglise", T("Église lumineuse")}, {"doux", T("Doux, peau")},
		{"contraste", T("Contrasté")},    {"nb", T("Noir et blanc")},     {"vintage", T("Vintage")}};
}

void applyLook(obs_data_t *s, const QString &key)
{
	resetColor(s);
	auto set = [s](const char *k, double v) { obs_data_set_double(s, k, v); };
	if (key == "chaud") {
		set("temperature", 0.35);
		set("saturation", 0.08);
		set("gain_hue", 35);
		set("gain_amount", 0.08);
	} else if (key == "froid") {
		set("temperature", -0.35);
		set("tint", -0.05);
		set("contrast", 0.08);
	} else if (key == "cinema") {
		// Teal shadows, warm highlights, a little contrast and vignette.
		set("contrast", 0.18);
		set("saturation", -0.1);
		set("lift_hue", 195);
		set("lift_amount", 0.12);
		set("gain_hue", 30);
		set("gain_amount", 0.1);
		set("vignette", 0.35);
	} else if (key == "eglise") {
		set("exposure", 0.25);
		set("shadows", 0.35);
		set("highlights", -0.2);
		set("temperature", 0.15);
		set("vibrance", 0.2);
	} else if (key == "doux") {
		set("contrast", -0.12);
		set("highlights", -0.25);
		set("temperature", 0.1);
		set("saturation", -0.05);
		set("gamma_level", 0.06);
	} else if (key == "contraste") {
		set("contrast", 0.3);
		set("blacks", 0.25);
		set("vibrance", 0.25);
	} else if (key == "nb") {
		set("saturation", -1.0);
		set("contrast", 0.15);
	} else if (key == "vintage") {
		set("saturation", -0.25);
		set("lift_level", 0.12);
		set("gain_level", -0.06);
		set("temperature", 0.25);
		set("tint", 0.08);
		set("vignette", 0.4);
	}
}
} // namespace grade
