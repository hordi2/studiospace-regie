#include "cinelut.h"
#include "../ui/i18n.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTextStream>
#include <algorithm>
#include <cmath>

#define T(s) i18n::t(s)

namespace cinelut {
namespace {

struct Tone {
	double r = 0, g = 0, b = 0;
};

// One look = a set of film settings, read by the shared pipeline below.
struct Params {
	double temp = 0, tint = 0; // white balance: + warmer / + more magenta
	double exposure = 0;       // stops
	double contrast = 0.25;    // 0 flat … 1 strong S curve
	double pivot = 0.42;       // where the S curve turns
	double lift = 0.0;         // black floor (matte film when > 0)
	double white = 0.985;      // white ceiling (highlights never reach pure white)
	double shadowDetail = 0.0; // opens the deep shadows (detail of dark skin)
	double sat = 1.0;
	double hiDesat = 0.25, shDesat = 0.3; // film loses colour at both ends
	double density = 0.10;               // saturated colours get deeper
	Tone shadows, highlights;            // split tone (small offsets)
	double greenShift = 0;               // degrees: + towards teal, - towards olive
	double greenSat = 1.0;
	double blueSat = 1.0;
	double skinProtect = 0.85; // how much skin escapes the look's colour moves
	double skinWarm = 0.0;     // extra natural warmth on skin
	double skinSat = 1.0;
	bool mono = false;
	double monoR = 0.30, monoG = 0.59, monoB = 0.11; // film channel weights
	Tone monoTint;
};

struct Entry {
	Look look;
	Params p;
};

const QVector<Entry> &table()
{
	static const QVector<Entry> t = [] {
		QVector<Entry> v;
		auto add = [&](const char *id, const char *name, const char *blurb, auto set) {
			Params p;
			set(p);
			v.append({{id, name, blurb}, p});
		};
		add("cine_naturel", "Ciné naturel", "Le rendu film le plus fidèle : contraste doux, hautes lumières qui ne brûlent pas.",
		    [](Params &p) {
			    p.contrast = 0.36;
			    p.density = 0.14;
			    p.shadows = {-0.008, 0.002, 0.010};
			    p.highlights = {0.008, 0.004, -0.006};
			    p.greenShift = 8;
			    p.greenSat = 0.88;
		    });
		add("pellicule_2383", "Pellicule cinéma", "L'image des films en salle : noirs riches, peau chaude, ombres légèrement cyan.",
		    [](Params &p) {
			    p.temp = 0.08;
			    p.contrast = 0.55;
			    p.pivot = 0.45;
			    p.density = 0.22;
			    p.sat = 0.92;
			    p.shadows = {-0.040, 0.008, 0.045};
			    p.highlights = {0.040, 0.018, -0.035};
			    p.greenShift = 22;
			    p.greenSat = 0.78;
			    p.skinProtect = 1.0;
			    p.white = 0.965;
		    });
		add("eterna", "Eterna doux", "Douceur et retenue : peu de contraste, couleurs posées, verts froids. Interviews et récits.",
		    [](Params &p) {
			    p.contrast = 0.10;
			    p.lift = 0.035;
			    p.sat = 0.70;
			    p.temp = -0.06;
			    p.greenShift = 30;
			    p.greenSat = 0.65;
			    p.hiDesat = 0.4;
			    p.shadows = {-0.010, 0.006, 0.014};
			    p.white = 0.955;
		    });
		add("teal_orange", "Teal & orange subtil", "Le classique des films d'action, en léger : décors bleu-vert, peau chaude et naturelle.",
		    [](Params &p) {
			    p.contrast = 0.42;
			    p.shadows = {-0.065, 0.012, 0.065};
			    p.highlights = {0.050, 0.014, -0.050};
			    p.greenShift = 45;
			    p.greenSat = 0.70;
			    p.blueSat = 1.05;
			    p.skinProtect = 1.0;
			    p.skinWarm = 0.8;
			    p.density = 0.18;
		    });
		add("heure_doree", "Heure dorée", "La lumière de fin d'après-midi : chaleur douce, hautes lumières ambrées.",
		    [](Params &p) {
			    p.temp = 0.32;
			    p.tint = 0.03;
			    p.contrast = 0.28;
			    p.highlights = {0.045, 0.020, -0.040};
			    p.shadows = {0.012, 0.0, -0.014};
			    p.greenShift = -16;
			    p.greenSat = 0.75;
			    p.white = 0.97;
		    });
		add("portrait_chaleureux", "Portrait chaleureux", "Fait pour les visages : peau lumineuse et douce, contraste tendre.",
		    [](Params &p) {
			    p.temp = 0.05;
			    p.contrast = 0.18;
			    p.lift = 0.012;
			    p.shadowDetail = 0.35;
			    p.sat = 0.92;
			    p.skinWarm = 0.7;
			    p.skinSat = 1.04;
			    p.highlights = {0.012, 0.006, -0.006};
		    });
		add("peau_riche", "Tons chair riches", "Pensé pour les peaux noires et métissées : détail dans les ombres, éclat naturel, fonds neutres.",
		    [](Params &p) {
			    p.contrast = 0.30;
			    p.shadowDetail = 0.7;
			    p.skinProtect = 1.0;
			    p.skinWarm = 0.6;
			    p.skinSat = 1.08;
			    p.sat = 0.92;
			    p.density = 0.08;
			    p.shDesat = 0.15;
		    });
		add("studio_propre", "Studio propre", "Podcasts et plateaux : net, neutre, contrasté juste ce qu'il faut, blancs propres.",
		    [](Params &p) {
			    p.contrast = 0.32;
			    p.sat = 1.0;
			    p.density = 0.06;
			    p.white = 0.99;
			    p.shadowDetail = 0.2;
		    });
		add("lumiere_douce", "Lumière douce", "Cultes et cérémonies : lumineux, chaleureux, une douceur presque spirituelle.",
		    [](Params &p) {
			    p.temp = 0.12;
			    p.exposure = 0.18;
			    p.contrast = 0.12;
			    p.lift = 0.03;
			    p.sat = 0.86;
			    p.highlights = {0.025, 0.016, 0.004};
			    p.hiDesat = 0.45;
			    p.white = 0.97;
		    });
		add("documentaire", "Documentaire", "Réaliste et sobre : couleurs vraies un peu retenues, aucune dominante.",
		    [](Params &p) {
			    p.contrast = 0.26;
			    p.sat = 0.80;
			    p.greenSat = 0.82;
			    p.density = 0.10;
			    p.greenShift = 6;
		    });
		add("drame", "Drame contrasté", "Noirs profonds mais détaillés, ombres froides, visages qui ressortent.",
		    [](Params &p) {
			    p.exposure = -0.30;
			    p.contrast = 0.72;
			    p.pivot = 0.48;
			    p.shadowDetail = 0.35;
			    p.sat = 0.78;
			    p.shadows = {-0.040, -0.006, 0.050};
			    p.skinProtect = 1.0;
			    p.skinWarm = 0.6;
			    p.density = 0.25;
			    p.white = 0.955;
		    });
		add("nuit_americaine", "Nuit bleue", "Scènes de nuit : bleu lunaire discret, couleurs éteintes, peau préservée.",
		    [](Params &p) {
			    p.temp = -0.45;
			    p.exposure = -0.65;
			    p.contrast = 0.40;
			    p.sat = 0.55;
			    p.shadows = {-0.020, 0.004, 0.060};
			    p.highlights = {-0.010, 0.006, 0.030};
			    p.skinProtect = 0.5;
			    p.white = 0.92;
		    });
		add("sans_blanchiment", "Sans blanchiment", "Bleach bypass : argenté, désaturé, très contrasté. Clips et moments forts.",
		    [](Params &p) {
			    p.contrast = 0.78;
			    p.sat = 0.42;
			    p.density = 0.3;
			    p.skinProtect = 0.35;
			    p.hiDesat = 0.5;
			    p.highlights = {0.0, 0.004, 0.010};
			    p.white = 0.97;
		    });
		add("argentique_nb", "Noir et blanc argentique", "Le noir et blanc des films : grain de lumière, peaux claires, ciels profonds.",
		    [](Params &p) {
			    p.mono = true;
			    p.monoR = 0.45;
			    p.monoG = 0.45;
			    p.monoB = 0.10;
			    p.contrast = 0.6;
			    p.shadowDetail = 0.3;
			    p.monoTint = {0.008, 0.002, -0.010};
			    p.white = 0.97;
		    });
		add("matin_froid", "Matin froid", "Fraîcheur du petit matin : bleu pâle, contraste léger, couleurs calmes.",
		    [](Params &p) {
			    p.temp = -0.26;
			    p.contrast = 0.18;
			    p.lift = 0.025;
			    p.sat = 0.74;
			    p.highlights = {-0.012, 0.008, 0.028};
			    p.greenShift = 18;
			    p.skinProtect = 0.8;
		    });
		add("desert", "Ambre", "Chaleur sèche et ambrée, verts éteints : voyages, extérieurs, terre.",
		    [](Params &p) {
			    p.temp = 0.26;
			    p.contrast = 0.34;
			    p.greenShift = -32;
			    p.greenSat = 0.45;
			    p.blueSat = 0.7;
			    p.sat = 0.88;
			    p.shadows = {0.018, 0.006, -0.020};
			    p.highlights = {0.025, 0.012, -0.030};
		    });
		add("pellicule_70", "Pellicule années 70", "Noirs délavés, jaunes chauds, ombres vertes : nostalgie élégante.",
		    [](Params &p) {
			    p.temp = 0.12;
			    p.contrast = 0.22;
			    p.lift = 0.085;
			    p.white = 0.93;
			    p.sat = 0.80;
			    p.shadows = {-0.014, 0.030, 0.004};
			    p.highlights = {0.040, 0.026, -0.045};
			    p.greenShift = -18;
		    });
		add("ville_nuit", "Ville la nuit", "Néons et lumières de ville domptés : noirs denses, couleurs riches mais propres.",
		    [](Params &p) {
			    p.contrast = 0.52;
			    p.exposure = -0.18;
			    p.sat = 0.90;
			    p.density = 0.32;
			    p.shadows = {-0.018, 0.0, 0.045};
			    p.highlights = {0.012, 0.0, 0.018};
			    p.blueSat = 0.85;
			    p.skinProtect = 1.0;
			    p.hiDesat = 0.45;
		    });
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

// Hue in degrees (0 red, 120 green, 240 blue) and chroma.
void hueChroma(double r, double g, double b, double &h, double &c)
{
	const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
	c = mx - mn;
	if (c < 1e-6) {
		h = 0;
		return;
	}
	if (mx == r)
		h = 60 * std::fmod((g - b) / c + 6, 6.0);
	else if (mx == g)
		h = 60 * ((b - r) / c + 2);
	else
		h = 60 * ((r - g) / c + 4);
}

double gauss(double x, double mid, double width)
{
	double d = std::fabs(x - mid);
	d = std::min(d, 360 - d);
	return std::exp(-(d / width) * (d / width));
}

// Normalised S curve: linear when strength is 0.
double sCurve(double x, double strength, double pivot)
{
	const double k = 0.001 + 9 * strength;
	auto sig = [&](double v) { return 1 / (1 + std::exp(-k * (v - pivot))); };
	const double a = sig(0), b = sig(1);
	return (sig(x) - a) / (b - a);
}

// Turns the chroma of a colour around its luminance (hue rotation).
void rotateChroma(double &r, double &g, double &b, double degrees)
{
	if (std::fabs(degrees) < 1e-6)
		return;
	const double y = luma(r, g, b);
	const double cb = (b - y) / 1.8556, cr = (r - y) / 1.5748;
	const double a = degrees * M_PI / 180, ca = std::cos(a), sa = std::sin(a);
	const double cb2 = cb * ca - cr * sa, cr2 = cb * sa + cr * ca;
	r = y + 1.5748 * cr2;
	b = y + 1.8556 * cb2;
	g = (y - 0.2126 * r - 0.0722 * b) / 0.7152;
}

} // namespace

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

void transform(const QString &id, double &r, double &g, double &b)
{
	const Params *pp = paramsOf(id);
	if (!pp)
		return;
	const Params &p = *pp;

	// Skin: orange hues of moderate saturation, from very dark to light.
	double h0, c0;
	hueChroma(r, g, b, h0, c0);
	const double v0 = std::max({r, g, b});
	const double satHsv = v0 > 1e-6 ? c0 / v0 : 0;
	const double skin = gauss(h0, 27, 17) * smooth(0.03, 0.10, c0) * smooth(0.04, 0.14, v0) *
			    (1 - smooth(0.62, 0.85, satHsv)) * p.skinProtect;
	const double greens = gauss(h0, 110, 38) * smooth(0.02, 0.12, c0);
	const double blues = gauss(h0, 215, 30) * smooth(0.02, 0.12, c0);

	// 1. White balance and exposure, in linear light.
	auto lin = [](double v) { return std::pow(std::max(v, 0.0), 2.2); };
	auto disp = [](double v) { return std::pow(std::max(v, 0.0), 1 / 2.2); };
	double R = lin(r), G = lin(g), B = lin(b);
	const double e = std::pow(2.0, p.exposure);
	const double tr = 1 + 0.22 * p.temp, tb = 1 - 0.22 * p.temp, tg = 1 - 0.12 * p.tint;
	const double y0 = luma(R, G, B), y1 = luma(R * tr, G * tg, B * tb);
	const double keep = y1 > 1e-6 ? y0 / y1 : 1; // white balance keeps brightness
	R *= tr * keep * e;
	G *= tg * keep * e;
	B *= tb * keep * e;
	r = disp(R);
	g = disp(G);
	b = disp(B);

	// 2. Black and white film.
	if (p.mono) {
		const double m = p.monoR * r + p.monoG * g + p.monoB * b;
		r = g = b = m;
	} else {
		// 3. Colour: greens and blues, then saturation with the film fall-off.
		rotateChroma(r, g, b, p.greenShift * greens * (1 - skin));
		const double l = luma(r, g, b);
		double s = p.sat * (1 - p.hiDesat * smooth(0.72, 1.0, l) - p.shDesat * (1 - smooth(0.0, 0.22, l)));
		s *= 1 + (p.greenSat - 1) * greens;
		s *= 1 + (p.blueSat - 1) * blues;
		const double skinS = p.skinSat * (1 - 0.5 * p.shDesat * (1 - smooth(0.0, 0.22, l)));
		s = s + (skinS - s) * skin;
		r = l + (r - l) * s;
		g = l + (g - l) * s;
		b = l + (b - l) * s;
		// 4. Film density: rich colours get a little deeper, like on print film.
		double hh, cc;
		hueChroma(r, g, b, hh, cc);
		const double d = 1 - p.density * cc * (1 - 0.6 * skin);
		r *= d;
		g *= d;
		b *= d;
	}

	// 5. Tone curve: open shadows, S curve, soft shoulder, black floor and white ceiling.
	auto curve = [&](double x) {
		if (x > 0.78) // highlights roll off instead of clipping
			x = 0.78 + 0.22 * std::tanh((x - 0.78) / 0.22);
		x = std::clamp(x, 0.0, 1.0);
		x += p.shadowDetail * 0.18 * x * std::pow(1 - x, 3) * 3;
		x = sCurve(x, p.contrast, p.pivot);
		return p.lift + (p.white - p.lift) * x;
	};
	r = curve(r);
	g = curve(g);
	b = curve(b);

	// 6. Split tone, kept off the skin.
	const double l = luma(r, g, b);
	const double wS = (1 - l) * (1 - l) * (1 - 0.8 * skin), wH = l * l * (1 - 0.6 * skin);
	r += p.shadows.r * wS + p.highlights.r * wH;
	g += p.shadows.g * wS + p.highlights.g * wH;
	b += p.shadows.b * wS + p.highlights.b * wH;
	if (p.mono) {
		r += p.monoTint.r;
		g += p.monoTint.g;
		b += p.monoTint.b;
	}

	// 7. A little natural warmth on skin.
	if (p.skinWarm > 0 && skin > 0) {
		const double k = p.skinWarm * skin * smooth(0.05, 0.3, l);
		r += 0.022 * k;
		g += 0.006 * k;
		b -= 0.016 * k;
	}

	r = std::clamp(r, 0.0, 1.0);
	g = std::clamp(g, 0.0, 1.0);
	b = std::clamp(b, 0.0, 1.0);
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
	out << "# Rec.709 / sRGB in and out. StudioSpace cinema look.\n";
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
	// The version in the name rewrites the file when the looks are tuned.
	const QString path = QString("%1/%2_v1.cube").arg(dir, id);
	if (QFileInfo::exists(path) || writeCube(id, path))
		return path;
	return {};
}

QImage apply(const QImage &src, const QString &id, double amount)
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
			auto mix = [&](int c) { return int(std::lround((in[c] + (res[c] - in[c]) * a) * 255)); };
			line[x] = qRgb(mix(0), mix(1), mix(2));
		}
	}
	return img;
}

} // namespace cinelut
