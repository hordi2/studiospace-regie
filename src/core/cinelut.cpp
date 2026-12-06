#include "cinelut.h"
#include "../ui/i18n.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <random>

#define T(s) i18n::t(s)

namespace cinelut {
namespace {

// A soft bump on the hue wheel: hue vs hue, hue vs saturation, hue vs luminance.
struct Bump {
	double hue, width; // degrees
	double shift = 0;  // hue shift, degrees
	double sat = 1;    // saturation multiplier
	double lum = 0;    // luminance change, in log units
};

struct Params {
	// 2. Balance (log)
	double exposure = 0;          // stops, scene light
	double offset[3] = {0, 0, 0}; // printer lights
	// 3. Contrast (log)
	double contrast = 1.0, pivot = 0.40;
	double shadows[3] = {0, 0, 0}, mids[3] = {0, 0, 0}, highs[3] = {0, 0, 0}; // log wheels
	// 4. Curves
	double sat = 1.0, lowSat = 1.0, highSat = 0.85; // lum vs sat
	QVector<Bump> bumps;
	// 5. Skin qualifier
	double skinKey = 1.0;  // strength of the isolation
	double skinPull = 0.4; // pulls skin hue towards its natural centre
	double skinSat = 1.0, skinLight = 0.0, skinWarm = 0.0;
	// 6. Print
	double printExposure = 0;
	double crossSh[3] = {0, 0, 0}, crossHi[3] = {0, 0, 0};
	double density = 0.12;
	double black = 0.0, white = 1.0;
	bool mono = false;
	double monoW[3] = {0.40, 0.48, 0.12};
	// 7-8
	Finish finish;
	QStringList nodes; // the chain in words
};

struct Entry {
	Look look;
	Params p;
};

void set3(double *d, double a, double b, double c)
{
	d[0] = a;
	d[1] = b;
	d[2] = c;
}

const QVector<Entry> &table()
{
	static const QVector<Entry> t = [] {
		QVector<Entry> v;
		auto add = [&](const char *id, const char *name, const char *blurb, auto set) {
			Params p;
			set(p);
			v.append({{id, name, blurb}, p});
		};
		add("expedition", "Expédition", "Le grand film d'aventure : terre et peau chaudes, ombres et ciels bleu pétrole, matière dense.",
		    [](Params &p) {
			    set3(p.offset, 0.004, 0.0, -0.006);
			    p.contrast = 1.18;
			    set3(p.shadows, -0.012, 0.002, 0.014);
			    set3(p.highs, 0.012, 0.004, -0.012);
			    p.sat = 0.95;
			    p.bumps = {{105, 45, 42, 0.62, -0.02}, {60, 25, -6, 0.9, 0}, {215, 35, -12, 1.05, -0.03}, {30, 20, 0, 1.05, 0}};
			    p.skinLight = 0.015;
			    p.skinWarm = 0.4;
			    set3(p.crossSh, -0.010, 0.0, 0.012);
			    set3(p.crossHi, 0.012, 0.004, -0.010);
			    p.density = 0.15;
			    p.finish.skyDarken = 0.35;
			    set3(p.finish.skyTint, -0.01, 0.01, 0.02);
			    p.finish.faceLight = 0.25;
			    p.finish.vignette = 0.25;
			    p.finish.halation = 0.35;
			    p.finish.bloom = 0.15;
			    p.finish.grain = 0.35;
		    });
		add("terre_doree", "Terre dorée", "La lumière dorée des grands espaces : ocres, verts olive, hautes lumières qui brillent.",
		    [](Params &p) {
			    set3(p.offset, 0.010, 0.003, -0.014);
			    p.contrast = 1.10;
			    set3(p.highs, 0.014, 0.006, -0.016);
			    p.sat = 0.92;
			    p.bumps = {{105, 45, -30, 0.55, 0}, {60, 25, -4, 1.1, 0}, {215, 35, -10, 0.8, -0.01}};
			    p.skinWarm = 0.3;
			    set3(p.crossHi, 0.010, 0.004, -0.010);
			    p.finish.skyDarken = 0.2;
			    set3(p.finish.skyTint, 0.01, 0.005, -0.01);
			    p.finish.vignette = 0.3;
			    p.finish.halation = 0.45;
			    p.finish.bloom = 0.3;
			    p.finish.grain = 0.3;
		    });
		add("desert_brulant", "Désert brûlant", "Sable orange, ciel cyan profond, contraste fort : chaleur et immensité.",
		    [](Params &p) {
			    set3(p.offset, 0.012, 0.0, -0.018);
			    p.contrast = 1.28;
			    p.pivot = 0.42;
			    set3(p.shadows, -0.004, 0.002, 0.010);
			    p.bumps = {{25, 20, -4, 1.15, -0.01}, {55, 22, -12, 1.05, 0}, {210, 40, -20, 1.2, -0.05}, {105, 45, -30, 0.4, 0}};
			    p.skinWarm = 0.2;
			    p.density = 0.18;
			    p.finish.skyDarken = 0.5;
			    set3(p.finish.skyTint, -0.015, 0.0, 0.02);
			    p.finish.vignette = 0.3;
			    p.finish.halation = 0.3;
			    p.finish.grain = 0.3;
		    });
		add("foret_profonde", "Forêt profonde", "Verts émeraude sombres, mystère, visages éclairés qui ressortent de la nature.",
		    [](Params &p) {
			    p.exposure = -0.2;
			    p.contrast = 1.22;
			    set3(p.offset, -0.004, 0.002, 0.004);
			    set3(p.shadows, -0.010, 0.004, 0.012);
			    p.bumps = {{105, 45, 48, 0.7, -0.06}, {65, 22, 25, 0.65, -0.02}, {30, 18, 0, 1.05, 0}};
			    p.skinWarm = 0.6;
			    p.skinLight = 0.03;
			    p.finish.faceLight = 0.4;
			    p.finish.vignette = 0.4;
			    p.finish.halation = 0.2;
			    p.finish.grain = 0.35;
		    });
		add("savane", "Savane", "Herbes blondes, lumière poudrée et chaude, horizon doux : l'Afrique des grands espaces.",
		    [](Params &p) {
			    set3(p.offset, 0.008, 0.004, -0.012);
			    p.contrast = 1.05;
			    p.black = 0.02;
			    p.bumps = {{105, 45, -36, 0.5, 0}, {55, 22, -4, 1.08, 0}, {215, 35, 0, 0.85, -0.02}};
			    p.skinWarm = 0.3;
			    p.finish.skyDarken = 0.25;
			    set3(p.finish.skyTint, 0.01, 0.006, -0.006);
			    p.finish.bloom = 0.35;
			    p.finish.halation = 0.3;
			    p.finish.grain = 0.3;
		    });
		add("haute_montagne", "Haute montagne", "Air pur et froid, neige blanche et nette, ciels bleus intenses, peau qui garde sa chaleur.",
		    [](Params &p) {
			    set3(p.offset, -0.006, 0.0, 0.008);
			    p.contrast = 1.15;
			    set3(p.highs, -0.004, 0.002, 0.006);
			    p.bumps = {{215, 35, -6, 1.1, -0.04}, {105, 45, 28, 0.6, -0.02}};
			    p.skinWarm = 0.5;
			    p.finish.skyDarken = 0.4;
			    set3(p.finish.skyTint, -0.01, 0.0, 0.015);
			    p.finish.vignette = 0.2;
			    p.finish.halation = 0.15;
			    p.finish.grain = 0.25;
		    });
		add("fleuve", "Fleuve", "Chaleur humide : eaux turquoise, verts olive, contraste doux et lumineux.",
		    [](Params &p) {
			    p.exposure = 0.05;
			    p.black = 0.015;
			    set3(p.offset, 0.006, 0.004, -0.004);
			    set3(p.shadows, -0.006, 0.006, 0.006);
			    p.bumps = {{105, 45, -18, 0.68, 0}, {180, 30, 8, 1.1, 0}};
			    p.skinWarm = 0.3;
			    p.finish.bloom = 0.3;
			    p.finish.halation = 0.25;
			    p.finish.grain = 0.3;
			    p.finish.vignette = 0.2;
		    });
		add("crepuscule", "Crépuscule", "Ciels orange et rose, ombres bleu nuit : la fin du jour en pleine aventure.",
		    [](Params &p) {
			    set3(p.offset, 0.010, -0.004, 0.004);
			    p.contrast = 1.20;
			    set3(p.highs, 0.016, 0.0, -0.006);
			    set3(p.shadows, -0.004, -0.004, 0.018);
			    p.bumps = {{30, 20, 0, 1.15, 0}, {0, 18, 0, 1.05, 0}, {220, 35, 10, 1.1, 0}, {105, 45, -12, 0.7, -0.02}};
			    p.finish.skyDarken = 0.3;
			    set3(p.finish.skyTint, 0.01, -0.004, 0.01);
			    p.finish.halation = 0.5;
			    p.finish.bloom = 0.3;
			    p.finish.vignette = 0.3;
			    p.finish.grain = 0.3;
		    });
		add("pellicule_voyage", "Pellicule voyage", "Négatif cinéma tiré sur copie de projection : naturel, riche, avec halo et grain.",
		    [](Params &p) {
			    p.contrast = 1.12;
			    p.density = 0.18;
			    set3(p.crossSh, -0.012, 0.002, 0.012);
			    set3(p.crossHi, 0.014, 0.006, -0.012);
			    p.bumps = {{105, 45, 20, 0.72, 0}, {215, 35, 0, 0.9, 0}};
			    p.finish.halation = 0.4;
			    p.finish.grain = 0.45;
			    p.finish.vignette = 0.2;
		    });
		add("nuit_expedition", "Nuit d'expédition", "Nuit bleutée et profonde, feux et lampes qui gardent leur chaleur.",
		    [](Params &p) {
			    p.exposure = -1.5;
			    set3(p.offset, -0.03, -0.005, 0.04);
			    set3(p.highs, -0.02, 0.0, 0.025);
			    p.contrast = 1.2;
			    p.sat = 0.55;
			    p.finish.skyDarken = 0.6;
			    set3(p.finish.skyTint, -0.02, 0.0, 0.03);
			    p.bumps = {{30, 22, 0, 1.3, 0.01}, {215, 35, 0, 1.0, 0}, {105, 45, 30, 0.5, -0.03}};
			    p.skinWarm = 0.4;
			    p.finish.halation = 0.5;
			    p.finish.vignette = 0.45;
			    p.finish.grain = 0.4;
		    });
		add("epique", "Épique", "Contraste puissant, ciel assombri, verts éteints : la scène qui reste en mémoire.",
		    [](Params &p) {
			    p.contrast = 1.35;
			    p.pivot = 0.42;
			    p.sat = 0.85;
			    set3(p.shadows, -0.012, 0.0, 0.012);
			    set3(p.highs, 0.010, 0.004, -0.010);
			    p.bumps = {{105, 45, 32, 0.5, -0.03}, {215, 35, -10, 1.0, -0.05}};
			    p.skinLight = 0.02;
			    p.skinWarm = 0.4;
			    p.density = 0.2;
			    p.finish.skyDarken = 0.55;
			    set3(p.finish.skyTint, -0.01, 0.0, 0.012);
			    p.finish.vignette = 0.45;
			    p.finish.faceLight = 0.35;
			    p.finish.halation = 0.25;
			    p.finish.grain = 0.3;
		    });
		add("carnet_de_route", "Carnet de route", "Pellicule de voyage délavée et chaude, grain présent : souvenir et nostalgie.",
		    [](Params &p) {
			    p.contrast = 0.92;
			    p.black = 0.05;
			    p.white = 0.95;
			    set3(p.offset, 0.008, 0.004, -0.006);
			    p.sat = 0.82;
			    set3(p.shadows, -0.004, 0.010, 0.002);
			    p.bumps = {{105, 45, -22, 0.7, 0}};
			    p.finish.grain = 0.6;
			    p.finish.halation = 0.35;
			    p.finish.bloom = 0.25;
			    p.finish.vignette = 0.3;
		    });
		add("studio_propre", "Studio propre", "Podcasts et plateaux : net, neutre, une matière cinéma discrète.",
		    [](Params &p) {
			    p.contrast = 1.06;
			    p.density = 0.06;
			    p.bumps = {{110, 40, 0, 0.95, 0}};
			    p.finish.faceLight = 0.15;
			    p.finish.grain = 0.1;
		    });
		add("argentique_nb", "Noir et blanc argentique", "Noir et blanc de cinéma : noirs profonds, peau lumineuse, grain d'argent.",
		    [](Params &p) {
			    p.mono = true;
			    p.contrast = 1.25;
			    p.finish.grain = 0.55;
			    p.finish.vignette = 0.3;
			    p.finish.bloom = 0.15;
		    });
		// The node chain, in words, from the settings.
		for (Entry &e : v) {
			Params &p = e.p;
			QStringList n;
			n << T("Conversion Rec.709 → Log");
			n << T("Équilibre et exposition");
			n << T("Contraste et roues log");
			if (!p.mono)
				n << T("Courbes teinte / saturation / luminance");
			if (!p.mono && p.skinKey > 0)
				n << T("Peau isolée (qualificateur)");
			n << T("Émulation pellicule → Rec.709");
			if (p.finish.skyDarken > 0)
				n << T("Masque dégradé : ciel");
			if (p.finish.faceLight > 0)
				n << T("Masque ellipse : lumière du visage");
			if (p.finish.vignette > 0)
				n << T("Vignette");
			if (p.finish.halation > 0)
				n << T("Halation");
			if (p.finish.bloom > 0)
				n << T("Lueur");
			if (p.finish.grain > 0)
				n << T("Grain pellicule");
			p.nodes = n;
		}
		return v;
	}();
	return t;
}

const Params *paramsOf(const QString &id)
{
	for (const Entry &e : table())
		if (e.look.id == id)
			return &e.p;
	return nullptr;
}

double smooth(double a, double b, double x)
{
	const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3 - 2 * t);
}

double luma(double r, double g, double b)
{
	return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

double hueDist(double a, double b)
{
	double d = std::fabs(a - b);
	return std::min(d, 360 - d);
}

// StudioSpace Log: the ARRI LogC (EI 800) curve.
double logEncode(double x)
{
	return x > 0.010591 ? 0.247190 * std::log10(5.555556 * x + 0.052272) + 0.385537 : 5.367655 * x + 0.092809;
}
double logDecode(double t)
{
	return t > 0.149658 ? (std::pow(10.0, (t - 0.385537) / 0.247190) - 0.052272) / 5.555556 : (t - 0.092809) / 5.367655;
}

// Film print tone curve (scene light → display light).
double printCurve(double x)
{
	x = std::max(x, 0.0);
	return (x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14);
}

void toHsv(double r, double g, double b, double &h, double &s, double &v)
{
	const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), c = mx - mn;
	v = mx;
	s = mx > 1e-9 ? c / mx : 0;
	if (c < 1e-9)
		h = 0;
	else if (mx == r)
		h = 60 * std::fmod((g - b) / c + 6, 6.0);
	else if (mx == g)
		h = 60 * ((b - r) / c + 2);
	else
		h = 60 * ((r - g) / c + 4);
}

void fromHsv(double h, double s, double v, double &r, double &g, double &b)
{
	h = std::fmod(h + 360, 360.0);
	const double c = v * s, x = c * (1 - std::fabs(std::fmod(h / 60, 2.0) - 1)), m = v - c;
	double rr = 0, gg = 0, bb = 0;
	if (h < 60) { rr = c; gg = x; }
	else if (h < 120) { rr = x; gg = c; }
	else if (h < 180) { gg = c; bb = x; }
	else if (h < 240) { gg = x; bb = c; }
	else if (h < 300) { rr = x; bb = c; }
	else { rr = c; bb = x; }
	r = rr + m;
	g = gg + m;
	b = bb + m;
}

} // namespace

bool Finish::isEmpty() const
{
	return skyDarken <= 0 && faceLight <= 0 && vignette <= 0 && halation <= 0 && bloom <= 0 && grain <= 0;
}

QVector<Look> looks()
{
	QVector<Look> out;
	for (const Entry &e : table())
		out.append({e.look.id, T(e.look.name.toUtf8().constData()), T(e.look.blurb.toUtf8().constData())});
	return out;
}

QString nameOf(const QString &id)
{
	for (const Entry &e : table())
		if (e.look.id == id)
			return T(e.look.name.toUtf8().constData());
	return {};
}

Finish finishOf(const QString &id)
{
	const Params *p = paramsOf(id);
	return p ? p->finish : Finish();
}

QStringList nodesOf(const QString &id)
{
	const Params *p = paramsOf(id);
	return p ? p->nodes : QStringList();
}

void transform(const QString &id, double &r, double &g, double &b)
{
	const Params *pp = paramsOf(id);
	if (!pp)
		return;
	const Params &p = *pp;

	// 5. Skin key, taken on the source colour (soft qualifier).
	double h0, s0, v0;
	toHsv(r, g, b, h0, s0, v0);
	const double skin = p.mono ? 0
				   : p.skinKey * std::exp(-std::pow(hueDist(h0, 27) / 22, 2)) * smooth(0.04, 0.14, s0) *
					     (1 - smooth(0.70, 0.88, s0)) * smooth(0.05, 0.16, v0);

	// 1. CST: display → scene linear (highlights expanded) → log.
	double c[3] = {r, g, b};
	for (double &x : c) {
		const double lin = std::pow(std::clamp(x, 0.0, 1.0), 2.4);
		const double scene = lin / (1 - 0.8 * lin) * std::pow(2.0, p.exposure);
		x = logEncode(scene);
	}

	// 2-3. Printer lights, contrast around the pivot, log wheels.
	for (int i = 0; i < 3; ++i)
		c[i] = p.pivot + (c[i] + p.offset[i] - p.pivot) * p.contrast;
	{
		const double l = luma(c[0], c[1], c[2]);
		const double wS = 1 - smooth(0.15, 0.42, l), wH = smooth(0.38, 0.62, l);
		const double wM = std::max(0.0, 1 - wS - wH);
		for (int i = 0; i < 3; ++i)
			c[i] += p.shadows[i] * wS + p.mids[i] * wM + p.highs[i] * wH;
	}

	// 4-5. Curves and skin, in log.
	if (p.mono) {
		const double m = p.monoW[0] * c[0] + p.monoW[1] * c[1] + p.monoW[2] * c[2];
		c[0] = c[1] = c[2] = m;
	} else {
		double h, s, v;
		toHsv(c[0], c[1], c[2], h, s, v);
		double shift = 0, satMul = 1, lum = 0;
		const double colourful = smooth(0.03, 0.15, s);
		for (const Bump &bm : p.bumps) {
			const double w = std::exp(-std::pow(hueDist(h, bm.hue) / bm.width, 2)) * colourful * (1 - skin);
			shift += bm.shift * w;
			satMul *= 1 + (bm.sat - 1) * w;
			lum += bm.lum * w;
		}
		// skin: pulled towards its centre, its own saturation, light and warmth
		if (skin > 0) {
			double d = h - 24;
			if (d > 180) d -= 360;
			if (d < -180) d += 360;
			shift -= d * p.skinPull * skin;
			satMul *= 1 + (p.skinSat - 1) * skin;
			lum += p.skinLight * skin;
		}
		const double l = luma(c[0], c[1], c[2]);
		satMul *= p.sat * (1 + (p.lowSat - 1) * (1 - smooth(0.12, 0.30, l)) + (p.highSat - 1) * smooth(0.48, 0.62, l));
		// saturation in log space is strong: keep it gentle
		fromHsv(h + shift, std::clamp(s * satMul, 0.0, 1.0), v + lum, c[0], c[1], c[2]);
		if (skin > 0 && p.skinWarm > 0) {
			c[0] += 0.010 * p.skinWarm * skin;
			c[2] -= 0.010 * p.skinWarm * skin;
		}
	}

	// 6. Print: log → scene → print curve → display, crossover and density.
	const double pe = 0.62 * std::pow(2.0, p.printExposure);
	for (double &x : c) {
		x = std::pow(std::clamp(printCurve(logDecode(x) * pe), 0.0, 1.0), 1 / 2.4);
		x += 0.25 * x * std::pow(1 - x, 4); // keeps the detail of dark skin in the shadows
	}
	{
		const double l = luma(c[0], c[1], c[2]);
		const double wS = 4 * l * std::pow(1 - l, 2) * (1 - 0.7 * skin), wH = 4 * l * l * (1 - l) * (1 - 0.5 * skin);
		for (int i = 0; i < 3; ++i)
			c[i] += p.crossSh[i] * wS * 2 + p.crossHi[i] * wH * 2;
		const double mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]});
		const double d = 1 - p.density * (mx - mn) * (1 - 0.5 * skin);
		for (double &x : c)
			x = p.black + (p.white - p.black) * std::clamp(x * d, 0.0, 1.0);
	}
	r = c[0];
	g = c[1];
	b = c[2];
}

bool writeCube(const QString &id, const QString &path, int N)
{
	const Params *p = paramsOf(id);
	if (!p)
		return false;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
		return false;
	QTextStream out(&f);
	QString title;
	for (const Entry &e : table())
		if (e.look.id == id)
			title = e.look.name;
	out << "TITLE \"StudioSpace - " << title << "\"\n";
	out << "# Rec.709 in and out. Nodes: CST log, balance, contrast, hue curves, skin, film print.\n";
	out << "LUT_3D_SIZE " << N << "\n";
	for (int bi = 0; bi < N; ++bi)
		for (int gi = 0; gi < N; ++gi)
			for (int ri = 0; ri < N; ++ri) {
				double r = ri / double(N - 1), g = gi / double(N - 1), b = bi / double(N - 1);
				transform(id, r, g, b);
				out << QString::number(r, 'f', 6) << ' ' << QString::number(g, 'f', 6) << ' '
				    << QString::number(b, 'f', 6) << '\n';
			}
	return true;
}

QString cubeFile(const QString &id)
{
	if (!paramsOf(id))
		return {};
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/luts";
	QDir().mkpath(dir);
	const QString path = QString("%1/%2_v3.cube").arg(dir, id); // version: rewritten when tuned
	if (QFileInfo::exists(path) || writeCube(id, path))
		return path;
	return {};
}

// --- Spatial nodes ---------------------------------------------------------------

namespace {

struct Buf {
	int w = 0, h = 0;
	QVector<float> px; // rgb
	float *at(int x, int y) { return &px[(y * w + x) * 3]; }
};

void boxBlur(Buf &b, int radius)
{
	if (radius < 1)
		return;
	QVector<float> tmp(b.px.size());
	for (int pass = 0; pass < 3; ++pass) {
		// horizontal
		for (int y = 0; y < b.h; ++y)
			for (int ch = 0; ch < 3; ++ch) {
				double acc = 0;
				const int n = 2 * radius + 1;
				for (int k = -radius; k <= radius; ++k)
					acc += b.px[(y * b.w + std::clamp(k, 0, b.w - 1)) * 3 + ch];
				for (int x = 0; x < b.w; ++x) {
					tmp[(y * b.w + x) * 3 + ch] = float(acc / n);
					acc += b.px[(y * b.w + std::min(x + radius + 1, b.w - 1)) * 3 + ch] -
					       b.px[(y * b.w + std::max(x - radius, 0)) * 3 + ch];
				}
			}
		// vertical
		for (int x = 0; x < b.w; ++x)
			for (int ch = 0; ch < 3; ++ch) {
				double acc = 0;
				const int n = 2 * radius + 1;
				for (int k = -radius; k <= radius; ++k)
					acc += tmp[(std::clamp(k, 0, b.h - 1) * b.w + x) * 3 + ch];
				for (int y = 0; y < b.h; ++y) {
					b.px[(y * b.w + x) * 3 + ch] = float(acc / n);
					acc += tmp[(std::min(y + radius + 1, b.h - 1) * b.w + x) * 3 + ch] -
					       tmp[(std::max(y - radius, 0) * b.w + x) * 3 + ch];
				}
			}
	}
}

// Bright parts of the picture, blurred, at a quarter of the size.
Buf glowOf(const Buf &src, double threshold, double radiusFrac)
{
	Buf g;
	const int k = 4;
	g.w = std::max(1, src.w / k);
	g.h = std::max(1, src.h / k);
	g.px.resize(g.w * g.h * 3);
	for (int y = 0; y < g.h; ++y)
		for (int x = 0; x < g.w; ++x) {
			const float *s = &src.px[((y * k) * src.w + x * k) * 3];
			const double l = luma(s[0], s[1], s[2]);
			const double m = std::pow(std::max(0.0, (l - threshold) / (1 - threshold)), 1.5);
			float *d = g.at(x, y);
			for (int c = 0; c < 3; ++c)
				d[c] = float(s[c] * m);
		}
	boxBlur(g, std::max(1, int(radiusFrac * g.w)));
	return g;
}

void sampleGlow(Buf &g, double fx, double fy, float out[3])
{
	const double x = std::clamp(fx * g.w - 0.5, 0.0, g.w - 1.001), y = std::clamp(fy * g.h - 0.5, 0.0, g.h - 1.001);
	const int x0 = int(x), y0 = int(y);
	const double ax = x - x0, ay = y - y0;
	for (int c = 0; c < 3; ++c) {
		const double a = g.at(x0, y0)[c] * (1 - ax) + g.at(std::min(x0 + 1, g.w - 1), y0)[c] * ax;
		const double b = g.at(x0, std::min(y0 + 1, g.h - 1))[c] * (1 - ax) +
				 g.at(std::min(x0 + 1, g.w - 1), std::min(y0 + 1, g.h - 1))[c] * ax;
		out[c] = float(a * (1 - ay) + b * ay);
	}
}

} // namespace

QImage applyFinish(const QImage &src, const Finish &f, quint32 seed)
{
	if (f.isEmpty())
		return src;
	const QImage in = src.convertToFormat(QImage::Format_RGB32);
	Buf b;
	b.w = in.width();
	b.h = in.height();
	b.px.resize(b.w * b.h * 3);
	for (int y = 0; y < b.h; ++y) {
		const QRgb *line = reinterpret_cast<const QRgb *>(in.constScanLine(y));
		for (int x = 0; x < b.w; ++x) {
			float *d = b.at(x, y);
			d[0] = qRed(line[x]) / 255.f;
			d[1] = qGreen(line[x]) / 255.f;
			d[2] = qBlue(line[x]) / 255.f;
		}
	}
	Buf hal, blo;
	if (f.halation > 0)
		hal = glowOf(b, 0.70, 0.010);
	if (f.bloom > 0)
		blo = glowOf(b, 0.55, 0.035);
	std::mt19937 rng(seed);
	std::normal_distribution<float> noise(0.f, 1.f);
	const double aspect = double(b.w) / b.h;
	QImage out(b.w, b.h, QImage::Format_RGB32);
	for (int y = 0; y < b.h; ++y) {
		QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
		const double fy = (y + 0.5) / b.h;
		for (int x = 0; x < b.w; ++x) {
			const double fx = (x + 0.5) / b.w;
			float *c = b.at(x, y);
			double r = c[0], g = c[1], bl = c[2];
			// graduated sky
			if (f.skyDarken > 0 && fy < f.skyHeight) {
				const double w = std::pow(1 - fy / f.skyHeight, 2) * f.skyDarken;
				const double k = 1 - 0.5 * w;
				r = r * k + f.skyTint[0] * w;
				g = g * k + f.skyTint[1] * w;
				bl = bl * k + f.skyTint[2] * w;
			}
			// face light: a soft ellipse on the subject
			if (f.faceLight > 0) {
				const double dx = (fx - 0.5) / 0.30, dy = (fy - 0.42) / 0.40;
				const double w = 1 - smooth(0.3, 1.0, std::sqrt(dx * dx + dy * dy));
				const double k = 1 + 0.22 * f.faceLight * w;
				r *= k;
				g *= k;
				bl *= k;
			}
			// vignette
			if (f.vignette > 0) {
				const double dx = (fx - 0.5) * aspect / std::max(aspect, 1.0) * 2, dy = (fy - 0.5) * 2;
				const double w = smooth(0.55, 1.45, std::sqrt(dx * dx + dy * dy));
				const double k = 1 - 0.55 * f.vignette * w;
				r *= k;
				g *= k;
				bl *= k;
			}
			// halation (red-orange) and bloom (neutral), added as light
			auto screen = [](double a, double b) { return 1 - (1 - a) * (1 - std::clamp(b, 0.0, 1.0)); };
			if (f.halation > 0) {
				float s[3];
				sampleGlow(hal, fx, fy, s);
				// halation spreads around bright areas, not over them
				const double self = smooth(0.55, 0.9, luma(c[0], c[1], c[2]));
				const double e = luma(s[0], s[1], s[2]) * f.halation * 2.2 * (1 - self);
				r = screen(r, e * 1.0);
				g = screen(g, e * 0.32);
				bl = screen(bl, e * 0.12);
			}
			if (f.bloom > 0) {
				float s[3];
				sampleGlow(blo, fx, fy, s);
				r = screen(r, s[0] * f.bloom * 0.9);
				g = screen(g, s[1] * f.bloom * 0.9);
				bl = screen(bl, s[2] * f.bloom * 0.9);
			}
			// film grain, strongest in the mid-tones
			if (f.grain > 0) {
				const double l = luma(r, g, bl);
				const double n = noise(rng) * f.grain * 0.045 * (0.25 + 3 * l * (1 - l));
				r += n;
				g += n;
				bl += n;
			}
			line[x] = qRgb(int(std::clamp(r, 0.0, 1.0) * 255 + 0.5), int(std::clamp(g, 0.0, 1.0) * 255 + 0.5),
				       int(std::clamp(bl, 0.0, 1.0) * 255 + 0.5));
		}
	}
	return out;
}

QImage apply(const QImage &src, const QString &id, double amount, bool withFinish)
{
	const int N = 33;
	QVector<float> lut(N * N * N * 3);
	for (int bi = 0; bi < N; ++bi)
		for (int gi = 0; gi < N; ++gi)
			for (int ri = 0; ri < N; ++ri) {
				double r = ri / double(N - 1), g = gi / double(N - 1), b = bi / double(N - 1);
				transform(id, r, g, b);
				float *o = &lut[((bi * N + gi) * N + ri) * 3];
				o[0] = float(r);
				o[1] = float(g);
				o[2] = float(b);
			}
	QImage img = src.convertToFormat(QImage::Format_RGB32);
	const float a = float(std::clamp(amount, 0.0, 1.0));
	for (int y = 0; y < img.height(); ++y) {
		QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
		for (int x = 0; x < img.width(); ++x) {
			const float in[3] = {qRed(line[x]) / 255.f, qGreen(line[x]) / 255.f, qBlue(line[x]) / 255.f};
			float f[3];
			int i0[3];
			for (int c = 0; c < 3; ++c) {
				const float v = in[c] * (N - 1);
				i0[c] = std::min(int(v), N - 2);
				f[c] = v - i0[c];
			}
			float res[3] = {0, 0, 0};
			for (int corner = 0; corner < 8; ++corner) {
				const int dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
				const float w = (dr ? f[0] : 1 - f[0]) * (dg ? f[1] : 1 - f[1]) * (db ? f[2] : 1 - f[2]);
				const float *o = &lut[(((i0[2] + db) * N + (i0[1] + dg)) * N + (i0[0] + dr)) * 3];
				res[0] += w * o[0];
				res[1] += w * o[1];
				res[2] += w * o[2];
			}
			auto mix = [&](int c) { return int(std::lround(std::clamp(in[c] + (res[c] - in[c]) * a, 0.f, 1.f) * 255)); };
			line[x] = qRgb(mix(0), mix(1), mix(2));
		}
	}
	if (withFinish && amount > 0) {
		Finish f = finishOf(id);
		f.skyDarken *= amount;
		f.faceLight *= amount;
		f.vignette *= amount;
		f.halation *= amount;
		f.bloom *= amount;
		f.grain *= amount;
		img = applyFinish(img, f);
	}
	return img;
}

} // namespace cinelut
