#include "editrender.h"
#include "editai.h"
#include "mediareader.h"
#include "core/cinelut.h"
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QMutex>
#include <QElapsedTimer>
#include <cstdio>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

namespace edit {

// --- Helpers ---------------------------------------------------------------------------

void parallelRows(int rows, const std::function<void(int, int)> &fn)
{
	const int n = std::clamp(int(std::thread::hardware_concurrency()), 1, 32);
	if (rows < 64 || n == 1) {
		fn(0, rows);
		return;
	}
	std::vector<std::thread> pool;
	const int chunk = (rows + n - 1) / n;
	for (int i = 0; i < n; ++i) {
		const int a = i * chunk, b = std::min(rows, a + chunk);
		if (a < b)
			pool.emplace_back(fn, a, b);
	}
	for (auto &t : pool)
		t.join();
}

namespace {

double clamp01(double v)
{
	return std::clamp(v, 0.0, 1.0);
}

double smooth(double e0, double e1, double x)
{
	const double t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3 - 2 * t);
}

double easeOut(double t)
{
	t = clamp01(t);
	return 1 - std::pow(1 - t, 3);
}

double easeInOut(double t)
{
	t = clamp01(t);
	return t < 0.5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
}

quint32 hash32(quint32 x)
{
	x ^= x >> 16;
	x *= 0x7feb352d;
	x ^= x >> 15;
	x *= 0x846ca68b;
	x ^= x >> 16;
	return x;
}

// Primaries then look, on one display colour.
struct GradeLut {
	static constexpr int N = 33;
	std::vector<float> d; // N³ × 3, r fastest
};

void primaries(const Grade &g, double &r, double &gg, double &b)
{
	double c[3] = {r, gg, b};
	// White balance and exposure in linear light.
	const double e = std::pow(2.0, g.exposure);
	const double wb[3] = {1 + 0.12 * g.temperature + 0.04 * g.tint, 1 - 0.07 * g.tint, 1 - 0.14 * g.temperature + 0.04 * g.tint};
	for (int i = 0; i < 3; ++i) {
		double lin = std::pow(std::max(0.0, c[i]), 2.2) * e * wb[i];
		lin = lin / (1 + std::max(0.0, lin - 1) * 0.6); // soft shoulder above white
		c[i] = std::pow(std::max(0.0, lin), 1 / 2.2);
	}
	// Colour wheels (lift / gamma / gain), per channel.
	for (int i = 0; i < 3; ++i) {
		double v = c[i] * (1 + g.gain[i] * 1.5);
		v = v + g.lift[i] * 1.2 * (1 - std::min(1.0, v));
		v = std::pow(std::max(0.0, v), std::exp(-g.gamma[i] * 2.5));
		c[i] = v;
	}
	// Contrast around the mid-grey, softly bounded.
	if (g.contrast != 0) {
		const double k = 1 + g.contrast;
		for (double &v : c) {
			const double x = std::clamp(v, 0.0, 1.2);
			const double s = 0.45 + (x - 0.45) * k;
			// keep blacks and whites from clipping hard
			v = s < 0.05 ? 0.05 * std::exp((s - 0.05) / 0.05) : s;
		}
	}
	// Saturation (luma kept).
	if (g.saturation != 0) {
		const double y = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
		for (double &v : c)
			v = y + (v - y) * (1 + g.saturation);
	}
	r = c[0];
	gg = c[1];
	b = c[2];
}

QMutex g_lutMutex;
QHash<QString, QSharedPointer<GradeLut>> g_luts;

QSharedPointer<GradeLut> lutFor(const Grade &g)
{
	const QString key = g.key();
	{
		QMutexLocker lock(&g_lutMutex);
		auto it = g_luts.find(key);
		if (it != g_luts.end())
			return it.value();
	}
	auto lut = QSharedPointer<GradeLut>::create();
	const int N = GradeLut::N;
	const bool curvesOn = g.hasCurves();
	lut->d.resize(N * N * N * 3);
	parallelRows(N, [&](int b0, int b1) {
		for (int bi = b0; bi < b1; ++bi)
			for (int gi = 0; gi < N; ++gi)
				for (int ri = 0; ri < N; ++ri) {
					double r = ri / double(N - 1), gg = gi / double(N - 1), b = bi / double(N - 1);
					primaries(g, r, gg, b);
					r = clamp01(r);
					gg = clamp01(gg);
					b = clamp01(b);
					if (!g.look.isEmpty() && g.lookAmount > 0) {
						double lr = r, lg = gg, lb = b;
						cinelut::transform(g.look, lr, lg, lb);
						const double a = clamp01(g.lookAmount);
						r += (lr - r) * a;
						gg += (lg - gg) * a;
						b += (lb - b) * a;
					}
					// Shot match, then custom curves (display space).
					r = r * g.matchGain[0] + g.matchLift[0];
					gg = gg * g.matchGain[1] + g.matchLift[1];
					b = b * g.matchGain[2] + g.matchLift[2];
					if (curvesOn) {
						r = curveAt(g.curves[1], curveAt(g.curves[0], r));
						gg = curveAt(g.curves[2], curveAt(g.curves[0], gg));
						b = curveAt(g.curves[3], curveAt(g.curves[0], b));
					}
					float *o = &lut->d[((bi * N + gi) * N + ri) * 3];
					o[0] = float(clamp01(r));
					o[1] = float(clamp01(gg));
					o[2] = float(clamp01(b));
				}
	});
	QMutexLocker lock(&g_lutMutex);
	if (g_luts.size() > 64)
		g_luts.clear();
	g_luts.insert(key, lut);
	return lut;
}

// Per-pixel loop on RGB32 with a mask value.
template<typename F> void eachPixel(QImage &img, F fn)
{
	(void)img.bits(); // detach once here: scanLine() from several threads would each try to
	parallelRows(img.height(), [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
			for (int x = 0; x < img.width(); ++x)
				fn(x, y, line[x]);
		}
	});
}

QFont font(const QString &family, double px, int weight = QFont::Normal)
{
	QFont f(family);
	f.setPixelSize(std::max(1, int(px)));
	f.setWeight(QFont::Weight(weight));
	f.setHintingPreference(QFont::PreferNoHinting);
	return f;
}

QImage toPremul(const QImage &img)
{
	return img.format() == QImage::Format_ARGB32_Premultiplied ? img : img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage canvasLayer(int w, int h)
{
	QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	return img;
}

struct AnimState {
	double dx = 0, dy = 0, scale = 1, rot = 0, opacity = 1, blur = 0;
};

void animate(AnimState &s, const QString &id, double p, bool in)
{
	// p: 0 = hidden, 1 = settled
	const double e = easeOut(p);
	const double k = 1 - e;
	if (id == "fondu")
		s.opacity *= e;
	else if (id == "glisser_gauche")
		s.dx -= k * 1.0, s.opacity *= smooth(0, 0.4, p);
	else if (id == "glisser_droite")
		s.dx += k * 1.0, s.opacity *= smooth(0, 0.4, p);
	else if (id == "glisser_haut")
		s.dy += k * 0.6, s.opacity *= smooth(0, 0.4, p);
	else if (id == "glisser_bas")
		s.dy -= k * 0.6, s.opacity *= smooth(0, 0.4, p);
	else if (id == "zoom")
		s.scale *= 0.6 + 0.4 * e, s.opacity *= smooth(0, 0.5, p);
	else if (id == "zoom_inverse")
		s.scale *= 1 + 0.5 * k, s.opacity *= smooth(0, 0.5, p);
	else if (id == "rebond") {
		const double b = p >= 1 ? 1 : 1 - std::exp(-6 * p) * std::cos(p * 14);
		s.scale *= std::max(0.0, b);
		s.opacity *= smooth(0, 0.25, p);
	} else if (id == "tourner")
		s.rot += (in ? -1 : 1) * k * 90, s.scale *= 0.7 + 0.3 * e, s.opacity *= smooth(0, 0.5, p);
	else if (id == "flou")
		s.blur += k * 0.04, s.opacity *= smooth(0, 0.5, p);
}

QString defaultFamily()
{
	return QStringLiteral("DM Sans");
}

// One pass over the picture: the colour LUT (primaries + look), then the
// look's spatial nodes (sky, face light, vignette, halation, bloom, grain),
// spread over all cores. The glows are computed on a quarter-size copy and
// sampled back: fast enough for 4K video.
// A glow at quarter size, as float RGB, sampled back with per-row and
// per-column tables (no per-pixel division).
struct Glow {
	int w = 0, h = 0;
	std::vector<float> px; // rgb
	std::vector<int> x0, x1, y0, y1;
	std::vector<float> ax, ay;
	bool isNull() const { return px.empty(); }
	void tables(int W, int H)
	{
		x0.resize(W), x1.resize(W), ax.resize(W), y0.resize(H), y1.resize(H), ay.resize(H);
		for (int x = 0; x < W; ++x) {
			const float f = std::clamp((x + 0.5f) * w / W - 0.5f, 0.f, w - 1.001f);
			x0[x] = int(f), x1[x] = std::min(int(f) + 1, w - 1), ax[x] = f - int(f);
		}
		for (int y = 0; y < H; ++y) {
			const float f = std::clamp((y + 0.5f) * h / H - 0.5f, 0.f, h - 1.001f);
			y0[y] = int(f), y1[y] = std::min(int(f) + 1, h - 1), ay[y] = f - int(f);
		}
	}
	inline void at(int x, int y, float out[3]) const
	{
		const float *a = &px[(y0[y] * w + x0[x]) * 3], *b = &px[(y0[y] * w + x1[x]) * 3];
		const float *c = &px[(y1[y] * w + x0[x]) * 3], *d = &px[(y1[y] * w + x1[x]) * 3];
		const float fx = ax[x], fy = ay[y];
		for (int i = 0; i < 3; ++i) {
			const float top = a[i] + (b[i] - a[i]) * fx, bot = c[i] + (d[i] - c[i]) * fx;
			out[i] = top + (bot - top) * fy;
		}
	}
};

Glow glowOf(const QImage &quarterGraded, double threshold, double radiusFrac)
{
	// Threshold curve as a table (luma 0..255).
	float curve[256];
	for (int v = 0; v < 256; ++v)
		curve[v] = float(std::pow(std::max(0.0, (v / 255.0 - threshold) / (1 - threshold)), 1.5));
	QImage g = quarterGraded.copy();
	for (int y = 0; y < g.height(); ++y) {
		QRgb *l = reinterpret_cast<QRgb *>(g.scanLine(y));
		for (int x = 0; x < g.width(); ++x) {
			const int lum = (54 * qRed(l[x]) + 183 * qGreen(l[x]) + 19 * qBlue(l[x])) >> 8;
			const float m = curve[std::min(255, lum)];
			l[x] = qRgb(int(qRed(l[x]) * m), int(qGreen(l[x]) * m), int(qBlue(l[x]) * m));
		}
	}
	const double r = std::max(1.0, radiusFrac * g.width() * 2.2);
	const double f = std::max(1.0, r / 1.5);
	const QImage tiny = g.scaled(std::max(1, int(g.width() / f)), std::max(1, int(g.height() / f)), Qt::IgnoreAspectRatio,
				     Qt::SmoothTransformation);
	const QImage back = tiny.scaled(g.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
	Glow out;
	out.w = back.width();
	out.h = back.height();
	out.px.resize(size_t(out.w) * out.h * 3);
	for (int y = 0; y < out.h; ++y) {
		const QRgb *l = reinterpret_cast<const QRgb *>(back.constScanLine(y));
		for (int x = 0; x < out.w; ++x) {
			float *d = &out.px[(y * out.w + x) * 3];
			d[0] = qRed(l[x]) / 255.f;
			d[1] = qGreen(l[x]) / 255.f;
			d[2] = qBlue(l[x]) / 255.f;
		}
	}
	return out;
}

thread_local quint32 m_grainSeed = 1;

void gradePass(QImage &img, const GradeLut *lut, const cinelut::Finish *fin)
{
	const int W = img.width(), H = img.height();
	const int N = GradeLut::N;
	int i0[256];
	float fr[256];
	for (int v = 0; v < 256; ++v) {
		const float x = v / 255.f * (N - 1);
		i0[v] = std::min(int(x), N - 2);
		fr[v] = x - i0[v];
	}
	const cinelut::Finish f = fin ? *fin : cinelut::Finish();
	const bool finish = fin && !fin->isEmpty();
	Glow hal, blo;
	if (finish && (f.halation > 0 || f.bloom > 0)) {
		QImage q = img.scaled(std::max(1, W / 4), std::max(1, H / 4), Qt::IgnoreAspectRatio, Qt::FastTransformation)
				   .convertToFormat(QImage::Format_RGB32);
		if (lut)
			gradePass(q, lut, nullptr);
		if (f.halation > 0) {
			hal = glowOf(q, 0.70, 0.010);
			hal.tables(W, H);
		}
		if (f.bloom > 0) {
			blo = glowOf(q, 0.55, 0.035);
			blo.tables(W, H);
		}
	}
	const double aspect = double(W) / std::max(1, H);
	std::vector<float> faceX, vigX, faceY, vigY, sky;
	if (finish) {
		faceX.resize(W), vigX.resize(W), faceY.resize(H), vigY.resize(H), sky.resize(H);
		for (int x = 0; x < W; ++x) {
			const double fx = (x + 0.5) / W;
			faceX[x] = float(std::pow((fx - 0.5) / 0.30, 2));
			vigX[x] = float(std::pow((fx - 0.5) * aspect / std::max(aspect, 1.0) * 2, 2));
		}
		for (int y = 0; y < H; ++y) {
			const double fy = (y + 0.5) / H;
			faceY[y] = float(std::pow((fy - 0.42) / 0.40, 2));
			vigY[y] = float(std::pow((fy - 0.5) * 2, 2));
			sky[y] = f.skyDarken > 0 && fy < f.skyHeight ? float(std::pow(1 - fy / f.skyHeight, 2) * f.skyDarken) : 0.f;
		}
	}
	auto sm = [](float e0, float e1, float x) {
		const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
		return t * t * (3 - 2 * t);
	};
	const float *d = lut ? lut->d.data() : nullptr;
	const quint32 seed = m_grainSeed;
	(void)img.bits(); // detach before the threads write (shared images would detach in each thread)
	parallelRows(H, [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
			for (int x = 0; x < W; ++x) {
				const QRgb p = line[x];
				float r, g, b;
				if (d) {
					const int ir0 = qRed(p), ig0 = qGreen(p), ib0 = qBlue(p);
					const int ir = i0[ir0], ig = i0[ig0], ib = i0[ib0];
					const float fr0 = fr[ir0], fg = fr[ig0], fb = fr[ib0];
					const float *c000 = d + ((ib * N + ig) * N + ir) * 3;
					constexpr int sx = 3, sy = GradeLut::N * 3, sz = GradeLut::N * GradeLut::N * 3;
					float out[3];
					for (int c = 0; c < 3; ++c) {
						const float c00 = c000[c] + (c000[sx + c] - c000[c]) * fr0;
						const float c10 = c000[sy + c] + (c000[sy + sx + c] - c000[sy + c]) * fr0;
						const float c01 = c000[sz + c] + (c000[sz + sx + c] - c000[sz + c]) * fr0;
						const float c11 = c000[sz + sy + c] + (c000[sz + sy + sx + c] - c000[sz + sy + c]) * fr0;
						const float c0 = c00 + (c10 - c00) * fg;
						const float c1 = c01 + (c11 - c01) * fg;
						out[c] = c0 + (c1 - c0) * fb;
					}
					r = out[0], g = out[1], b = out[2];
				} else {
					r = qRed(p) / 255.f, g = qGreen(p) / 255.f, b = qBlue(p) / 255.f;
				}
				if (finish) {
					const float l0 = 0.2126f * r + 0.7152f * g + 0.0722f * b;
					if (sky[y] > 0) {
						const float w = sky[y], k = 1 - 0.5f * w;
						r = r * k + float(f.skyTint[0]) * w;
						g = g * k + float(f.skyTint[1]) * w;
						b = b * k + float(f.skyTint[2]) * w;
					}
					float gain = 1;
					if (f.faceLight > 0)
						gain *= 1 + 0.22f * float(f.faceLight) * (1 - sm(0.3f, 1.0f, std::sqrt(faceX[x] + faceY[y])));
					if (f.vignette > 0)
						gain *= 1 - 0.55f * float(f.vignette) * sm(0.55f, 1.45f, std::sqrt(vigX[x] + vigY[y]));
					r *= gain, g *= gain, b *= gain;
					auto screen = [](float a, float v) { return 1 - (1 - a) * (1 - std::clamp(v, 0.f, 1.f)); };
					if (!hal.isNull()) {
						float s[3];
						hal.at(x, y, s);
						const float e = (0.2126f * s[0] + 0.7152f * s[1] + 0.0722f * s[2]) * float(f.halation) * 2.2f *
								(1 - sm(0.55f, 0.9f, l0));
						r = screen(r, e), g = screen(g, e * 0.32f), b = screen(b, e * 0.12f);
					}
					if (!blo.isNull()) {
						float s[3];
						blo.at(x, y, s);
						const float k = float(f.bloom) * 0.9f;
						r = screen(r, s[0] * k), g = screen(g, s[1] * k), b = screen(b, s[2] * k);
					}
					if (f.grain > 0) {
						const quint32 h1 = hash32(quint32(x) * 73856093u ^ quint32(y) * 19349663u ^ seed);
						const float n = ((h1 & 1023) + ((h1 >> 10) & 1023) + ((h1 >> 20) & 1023) - 1534.5f) / 512.f;
						const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
						const float dl = n * float(f.grain) * 0.045f * (0.25f + 3 * l * (1 - l));
						r += dl, g += dl, b += dl;
					}
				}
				line[x] = qRgba(int(std::clamp(r, 0.f, 1.f) * 255 + 0.5f), int(std::clamp(g, 0.f, 1.f) * 255 + 0.5f),
						int(std::clamp(b, 0.f, 1.f) * 255 + 0.5f), qAlpha(p));
			}
		}
	});
}

} // namespace

// --- Grading ---------------------------------------------------------------------------


void Renderer::applyGrade(QImage &img, const Grade &g)
{
	if (g.isNeutral())
		return;
	if (img.format() != QImage::Format_RGB32 && img.format() != QImage::Format_ARGB32_Premultiplied)
		img = img.convertToFormat(QImage::Format_RGB32);
	const QSharedPointer<GradeLut> lut = lutFor(g);
	cinelut::Finish f;
	const bool fin = !g.look.isEmpty() && g.lookAmount > 0 && g.finish > 0;
	if (fin) {
		f = cinelut::finishOf(g.look);
		const double a = g.lookAmount * g.finish;
		f.skyDarken *= a;
		f.faceLight *= a;
		f.vignette *= a;
		f.halation *= a;
		f.bloom *= a;
		f.grain *= a;
	}
	gradePass(img, lut.data(), fin ? &f : nullptr);
}

Renderer::Stats Renderer::stats(const QImage &src)
{
	Stats st;
	if (src.isNull())
		return st;
	const QImage img = src.scaled(std::min(src.width(), 320), std::min(src.height(), 180), Qt::IgnoreAspectRatio, Qt::FastTransformation)
				   .convertToFormat(QImage::Format_RGB32);
	double s1[3] = {0, 0, 0}, s2[3] = {0, 0, 0};
	const int n = img.width() * img.height();
	for (int y = 0; y < img.height(); ++y) {
		const QRgb *l = reinterpret_cast<const QRgb *>(img.constScanLine(y));
		for (int x = 0; x < img.width(); ++x) {
			const double v[3] = {qRed(l[x]) / 255.0, qGreen(l[x]) / 255.0, qBlue(l[x]) / 255.0};
			for (int c = 0; c < 3; ++c) {
				s1[c] += v[c];
				s2[c] += v[c] * v[c];
			}
		}
	}
	for (int c = 0; c < 3; ++c) {
		st.mean[c] = s1[c] / std::max(1, n);
		st.sd[c] = std::sqrt(std::max(0.0, s2[c] / std::max(1, n) - st.mean[c] * st.mean[c]));
	}
	return st;
}

QImage Renderer::blurred(const QImage &img, double radius)
{
	if (radius < 0.8)
		return img;
	// Down-scale, then up again with smoothing: a soft, fast blur at any size.
	const double f = std::max(1.0, radius / 1.5);
	const QSize small(std::max(1, int(img.width() / f)), std::max(1, int(img.height() / f)));
	QImage s = img.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	s = s.scaled(std::max(1, small.width() / 2) * 2 > 1 ? small : small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	return s.scaled(img.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(img.format());
}

static void rgbToHsl(float r, float g, float b, float &h, float &s, float &l)
{
	const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
	l = (mx + mn) / 2;
	const float d = mx - mn;
	if (d < 1e-5f) {
		h = 0;
		s = 0;
		return;
	}
	s = l > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
	if (mx == r)
		h = (g - b) / d + (g < b ? 6 : 0);
	else if (mx == g)
		h = (b - r) / d + 2;
	else
		h = (r - g) / d + 4;
	h *= 60;
}

QImage Renderer::keyMatte(QImage &img, const ChromaKey &k)
{
	if (img.format() != QImage::Format_RGB32)
		img = img.convertToFormat(QImage::Format_RGB32);
	const QColor kc(k.color);
	auto cbcr = [](double r, double g, double b, double &cb, double &cr) {
		cb = -0.1146 * r - 0.3854 * g + 0.5 * b;
		cr = 0.5 * r - 0.4542 * g - 0.0458 * b;
	};
	double kcb, kcr;
	cbcr(kc.redF(), kc.greenF(), kc.blueF(), kcb, kcr);
	const bool greenScreen = kc.green() >= kc.blue();
	QImage a(img.size(), QImage::Format_Grayscale8);
	(void)img.bits();
	parallelRows(img.height(), [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *l = reinterpret_cast<QRgb *>(img.scanLine(y));
			uchar *al = a.scanLine(y);
			for (int x = 0; x < img.width(); ++x) {
				double r = qRed(l[x]) / 255.0, g = qGreen(l[x]) / 255.0, b = qBlue(l[x]) / 255.0;
				double cb, cr;
				cbcr(r, g, b, cb, cr);
				const double av = k.alphaAt(cb, cr, kcb, kcr);
				al[x] = uchar(std::lround(av * 255));
				// Spill: the screen's colour reflected on the person is brought back.
				if (k.spill > 0) {
					if (greenScreen) {
						const double lim = std::max(r, b);
						if (g > lim)
							g -= (g - lim) * k.spill;
					} else {
						const double lim = std::max(r, g);
						if (b > lim)
							b -= (b - lim) * k.spill;
					}
					l[x] = qRgb(int(r * 255 + 0.5), int(g * 255 + 0.5), int(b * 255 + 0.5));
				}
			}
		}
	});
	return a;
}

QImage Renderer::withAlpha(const QImage &src, const QImage &alpha)
{
	QImage out = src.convertToFormat(QImage::Format_ARGB32);
	const QImage a = alpha.size() == out.size() ? alpha : alpha.scaled(out.size());
	parallelRows(out.height(), [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *l = reinterpret_cast<QRgb *>(out.scanLine(y));
			const uchar *al = a.constScanLine(y);
			for (int x = 0; x < out.width(); ++x)
				l[x] = qRgba(qRed(l[x]), qGreen(l[x]), qBlue(l[x]), al[x]);
		}
	});
	return out.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

void Renderer::applyQualifier(QImage &img, const Qualifier &q, bool showMask)
{
	if (!q.on)
		return;
	if (img.format() != QImage::Format_RGB32 && img.format() != QImage::Format_ARGB32_Premultiplied)
		img = img.convertToFormat(QImage::Format_RGB32);
	const float gain = float(std::pow(2.0, q.exposure * 1.2));
	const float sat = float(1 + q.saturation);
	const float warm = float(q.warmth * 0.10);
	const float shift = float(q.hueShift * 60);
	const float ch = std::cos(qDegreesToRadians(shift)), sh = std::sin(qDegreesToRadians(shift));
	// Hue rotation as a matrix (keeps luma), worked out once.
	const float k = 1.f / 3, sq = std::sqrt(k);
	const float m[3][3] = {{ch + (1 - ch) * k, k * (1 - ch) - sq * sh, k * (1 - ch) + sq * sh},
			       {k * (1 - ch) + sq * sh, ch + k * (1 - ch), k * (1 - ch) - sq * sh},
			       {k * (1 - ch) - sq * sh, k * (1 - ch) + sq * sh, ch + k * (1 - ch)}};
	(void)img.bits();
	parallelRows(img.height(), [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
			for (int x = 0; x < img.width(); ++x) {
				QRgb &p = line[x];
				const float r = qRed(p) / 255.f, g = qGreen(p) / 255.f, b = qBlue(p) / 255.f;
				float h, s, l;
				rgbToHsl(r, g, b, h, s, l);
				const float a = float(q.maskAt(h, s, l));
				if (showMask) {
					// DaVinci's highlight: the picked colours stay, the rest goes grey.
					const float yv = 0.2126f * r + 0.7152f * g + 0.0722f * b;
					const float gy = 0.25f + yv * 0.35f;
					p = qRgba(int((gy + (r - gy) * a) * 255), int((gy + (g - gy) * a) * 255), int((gy + (b - gy) * a) * 255), qAlpha(p));
					continue;
				}
				if (a <= 0.002f)
					continue;
				float o[3] = {r * gain, g * gain, b * gain};
				if (std::abs(shift) > 0.01f) {
					const float t[3] = {o[0], o[1], o[2]};
					for (int i = 0; i < 3; ++i)
						o[i] = m[i][0] * t[0] + m[i][1] * t[1] + m[i][2] * t[2];
				}
				const float yv = 0.2126f * o[0] + 0.7152f * o[1] + 0.0722f * o[2];
				for (float &v : o)
					v = yv + (v - yv) * sat;
				o[0] += warm;
				o[2] -= warm;
				const float in[3] = {r, g, b};
				int out[3];
				for (int i = 0; i < 3; ++i)
					out[i] = int(std::clamp(in[i] + (o[i] - in[i]) * a, 0.f, 1.f) * 255 + 0.5f);
				p = qRgba(out[0], out[1], out[2], qAlpha(p));
			}
		}
	});
}

void Renderer::applyWindow(QImage &img, const Window &w, bool showMask)
{
	if (!w.active())
		return;
	const int W = img.width(), H = img.height();
	const float aspect = float(W) / std::max(1, H);
	QImage soft;
	if (w.blur > 0)
		soft = blurred(img, w.blur * W * 0.03);
	const float gain = float(std::pow(2.0, w.exposure * 1.2));
	const float sat = float(1 + w.saturation);
	const float warm = float(w.warmth * 0.10);
	const float blurMix = float(std::min(1.0, w.blur * 3));
	// Everything costly is worked out once: the shape, the angle, and the gamma curves
	// (linear light in, a 4096-step table out), so a 4K frame stays fast.
	const int shape = w.shape == "degrade" ? 2 : w.shape == "rectangle" ? 1 : 0;
	const float an = float(qDegreesToRadians(w.angle)), ca = std::cos(an), sa = std::sin(an);
	const float f = float(std::max(0.02, w.feather));
	const float hx = float(std::max(0.01, w.w * aspect / 2)), hy = float(std::max(0.01, w.h / 2));
	const float cx = float(w.cx), cy = float(w.cy);
	const bool inv = w.invert;
	auto sm = [](float e0, float e1, float x) {
		const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
		return t * t * (3 - 2 * t);
	};
	static const auto tables = [] {
		struct T {
			float lin[256];
			uint8_t enc[4097];
		} t;
		for (int i = 0; i < 256; ++i)
			t.lin[i] = std::pow(i / 255.f, 2.2f);
		for (int i = 0; i <= 4096; ++i)
			t.enc[i] = uint8_t(std::clamp(std::pow(i / 4096.f, 1 / 2.2f) * 255.f + 0.5f, 0.f, 255.f));
		return t;
	}();
	auto encode = [&](float v) { return tables.enc[int(std::clamp(v, 0.f, 1.f) * 4096.f)]; };
	(void)img.bits();
	parallelRows(H, [&](int y0, int y1) {
		for (int y = y0; y < y1; ++y) {
			QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
			const QRgb *sl = soft.isNull() ? nullptr : reinterpret_cast<const QRgb *>(soft.constScanLine(y));
			const float dy = (y + 0.5f) / H - cy;
			for (int x = 0; x < W; ++x) {
				const float dx = ((x + 0.5f) / W - cx) * aspect;
				const float rx = dx * ca + dy * sa, ry = -dx * sa + dy * ca;
				float m;
				if (shape == 2) {
					m = sm(f * 0.5f, -f * 0.5f, ry);
				} else {
					const float d = shape == 1 ? std::max(std::abs(rx) / hx, std::abs(ry) / hy)
								   : std::sqrt((rx / hx) * (rx / hx) + (ry / hy) * (ry / hy));
					m = sm(1 + f * 0.5f, 1 - f * 0.5f, d);
				}
				if (inv)
					m = 1 - m;
				QRgb &p = line[x];
				if (showMask) {
					if (m < 0.999f) {
						const float k = 0.25f + 0.75f * m;
						p = qRgba(int(qRed(p) * k), int(qGreen(p) * k), int(qBlue(p) * k), qAlpha(p));
					}
					continue;
				}
				if (m <= 0.001f)
					continue;
				float l[3] = {tables.lin[qRed(p)], tables.lin[qGreen(p)], tables.lin[qBlue(p)]};
				if (sl) {
					const QRgb s = sl[x];
					const float s3[3] = {tables.lin[qRed(s)], tables.lin[qGreen(s)], tables.lin[qBlue(s)]};
					for (int i = 0; i < 3; ++i)
						l[i] += (s3[i] - l[i]) * blurMix;
				}
				// Exposure in linear light, then saturation and warmth on the encoded values.
				float o[3], c[3];
				for (int i = 0; i < 3; ++i)
					o[i] = encode(l[i] * gain) / 255.f;
				const float base[3] = {encode(l[0]) / 255.f, encode(l[1]) / 255.f, encode(l[2]) / 255.f};
				const float yv = 0.2126f * o[0] + 0.7152f * o[1] + 0.0722f * o[2];
				for (float &v : o)
					v = yv + (v - yv) * sat;
				o[0] += warm;
				o[2] -= warm;
				for (int i = 0; i < 3; ++i)
					c[i] = base[i] + (o[i] - base[i]) * m;
				p = qRgba(int(std::clamp(c[0], 0.f, 1.f) * 255 + 0.5f), int(std::clamp(c[1], 0.f, 1.f) * 255 + 0.5f),
					  int(std::clamp(c[2], 0.f, 1.f) * 255 + 0.5f), qAlpha(p));
			}
		}
	});
}

void Renderer::applyEffects(QImage &img, const QVector<Effect> &fx, qint64 ms)
{
	const int W = img.width(), H = img.height();
	for (const Effect &e : fx) {
		const double a = clamp01(e.amount);
		if (a <= 0)
			continue;
		if (e.id == "flou") {
			img = blurred(img, a * W * 0.025);
		} else if (e.id == "nettete") {
			const QImage b = blurred(img, std::max(1.5, W / 900.0));
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const QRgb q = reinterpret_cast<const QRgb *>(b.constScanLine(y))[x];
				auto s = [&](int v, int bv) { return std::clamp(int(v + (v - bv) * a * 1.6), 0, 255); };
				p = qRgba(s(qRed(p), qRed(q)), s(qGreen(p), qGreen(q)), s(qBlue(p), qBlue(q)), qAlpha(p));
			});
		} else if (e.id == "noir_blanc" || e.id == "sepia") {
			const bool sepia = e.id == "sepia";
			eachPixel(img, [&](int, int, QRgb &p) {
				const double y = 0.2126 * qRed(p) + 0.7152 * qGreen(p) + 0.0722 * qBlue(p);
				double t[3] = {y, y, y};
				if (sepia) {
					t[0] = std::min(255.0, y * 1.07 + 18);
					t[1] = y * 0.95 + 6;
					t[2] = y * 0.78;
				}
				p = qRgba(int(qRed(p) + (t[0] - qRed(p)) * a), int(qGreen(p) + (t[1] - qGreen(p)) * a),
					  int(qBlue(p) + (t[2] - qBlue(p)) * a), qAlpha(p));
			});
		} else if (e.id == "lueur") {
			QImage hi = img.copy();
			eachPixel(hi, [&](int, int, QRgb &p) {
				const double y = (0.2126 * qRed(p) + 0.7152 * qGreen(p) + 0.0722 * qBlue(p)) / 255;
				const double k = smooth(0.55, 0.95, y);
				p = qRgba(int(qRed(p) * k), int(qGreen(p) * k), int(qBlue(p) * k), qAlpha(p));
			});
			hi = blurred(hi, W * 0.02);
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const QRgb q = reinterpret_cast<const QRgb *>(hi.constScanLine(y))[x];
				auto scr = [&](int v, int g) { return int(255 - (255 - v) * (255 - g * a * 1.2) / 255.0); };
				p = qRgba(std::clamp(scr(qRed(p), qRed(q)), 0, 255), std::clamp(scr(qGreen(p), qGreen(q)), 0, 255),
					  std::clamp(scr(qBlue(p), qBlue(q)), 0, 255), qAlpha(p));
			});
		} else if (e.id == "grain") {
			const quint32 seed = quint32(ms / 33) * 2654435761u;
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const double y0 = (0.2126 * qRed(p) + 0.7152 * qGreen(p) + 0.0722 * qBlue(p)) / 255;
				const double n = (int(hash32(quint32(x * 73856093) ^ quint32(y * 19349663) ^ seed) & 255) - 127.5) / 127.5;
				const double k = n * a * 22 * (0.35 + 0.65 * 4 * y0 * (1 - y0));
				p = qRgba(std::clamp(int(qRed(p) + k), 0, 255), std::clamp(int(qGreen(p) + k), 0, 255),
					  std::clamp(int(qBlue(p) + k), 0, 255), qAlpha(p));
			});
		} else if (e.id == "vignette") {
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const double dx = (x + 0.5) / W - 0.5, dy = (y + 0.5) / H - 0.5;
				const double r = std::sqrt(dx * dx * 1.2 + dy * dy * 1.6);
				const double k = 1 - a * 0.85 * smooth(0.28, 0.85, r);
				p = qRgba(int(qRed(p) * k), int(qGreen(p) * k), int(qBlue(p) * k), qAlpha(p));
			});
		} else if (e.id == "bandes_cinema") {
			const double ratio = 1.85 + a * (2.39 - 1.85);
			// Wide frames get true scope bars; tall frames (9:16, 4:5) a lighter letterbox.
			const int band = W >= H ? std::max(0, int((H - W / ratio) / 2)) : int(H * (0.06 + 0.06 * a));
			if (band > 0) {
				QPainter pa(&img);
				pa.fillRect(0, 0, W, band, Qt::black);
				pa.fillRect(0, H - band, W, band, Qt::black);
			}
		} else if (e.id == "aberration") {
			const QImage src = img.copy();
			const double s = a * W * 0.006;
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const double dx = (x - W / 2.0) / (W / 2.0);
				const int off = int(std::lround(s * dx));
				const int xr = std::clamp(x - off, 0, W - 1), xb = std::clamp(x + off, 0, W - 1);
				const QRgb *l = reinterpret_cast<const QRgb *>(src.constScanLine(y));
				p = qRgba(qRed(l[xr]), qGreen(p), qBlue(l[xb]), qAlpha(p));
			});
		} else if (e.id == "miroir") {
			img = img.mirrored(true, false);
		} else if (e.id == "pixels") {
			const int cell = std::max(2, int(a * W / 40));
			const QImage s = img.scaled(std::max(1, W / cell), std::max(1, H / cell), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			img = s.scaled(W, H, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(img.format());
		} else if (e.id == "vhs") {
			const QImage src = img.copy();
			const int off = std::max(1, int(a * W * 0.004));
			const quint32 seed = quint32(ms / 40);
			eachPixel(img, [&](int x, int y, QRgb &p) {
				const QRgb *l = reinterpret_cast<const QRgb *>(src.constScanLine(y));
				const int jitter = (hash32(quint32(y / 3) ^ seed * 7919) % 100) < 3 ? off * 2 : 0;
				const QRgb r = l[std::clamp(x - off - jitter, 0, W - 1)], b = l[std::clamp(x + off, 0, W - 1)];
				double c[3] = {double(qRed(r)), double(qGreen(p)), double(qBlue(b))};
				const double yv = 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2];
				const double scan = (y / std::max(1, H / 360)) % 2 ? 1.0 : 1 - 0.12 * a;
				const double n = ((hash32(quint32(x) * 31 + quint32(y) * 977 + seed) & 63) - 31.5) * a * 0.6;
				for (double &v : c)
					v = (yv + (v - yv) * (1 - 0.3 * a)) * scan + n;
				p = qRgba(std::clamp(int(c[0] + 6 * a), 0, 255), std::clamp(int(c[1]), 0, 255),
					  std::clamp(int(c[2] + 4 * a), 0, 255), qAlpha(p));
			});
		} else if (e.id == "fuite_lumiere") {
			QPainter pa(&img);
			pa.setCompositionMode(QPainter::CompositionMode_Screen);
			const double t = ms / 1000.0;
			const double cx = W * (0.15 + 0.7 * (0.5 + 0.5 * std::sin(t * 0.7)));
			const double cy = H * (0.2 + 0.3 * (0.5 + 0.5 * std::sin(t * 0.43 + 1)));
			QRadialGradient g(cx, cy, W * 0.6);
			g.setColorAt(0, QColor(255, 150, 60, int(170 * a)));
			g.setColorAt(0.45, QColor(255, 70, 40, int(80 * a)));
			g.setColorAt(1, QColor(0, 0, 0, 0));
			pa.fillRect(img.rect(), g);
		}
		// "tremblement" moves the picture: handled with the transform.
	}
}

// --- Renderer --------------------------------------------------------------------------

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

QImage Renderer::stillAt(const QString &path, int w, int h, bool keepAspect)
{
	// A photo on the timeline is scaled once, not on every frame.
	const QString key = QString("%1|%2|%3|%4").arg(path).arg(w).arg(h).arg(keepAspect);
	auto it = m_stillsScaled.find(key);
	if (it != m_stillsScaled.end())
		return it.value();
	const QImage src = still(path);
	if (src.isNull())
		return src;
	if (m_stillsScaled.size() > 24)
		m_stillsScaled.clear();
	const QImage img = src.scaled(w, h, keepAspect ? Qt::KeepAspectRatio : Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	m_stillsScaled.insert(key, img);
	return img;
}

void Renderer::forget()
{
	m_readers.clear();
	m_stills.clear();
	m_stillsScaled.clear();
}

VideoReader *Renderer::reader(const QString &path)
{
	auto it = m_readers.find(path);
	if (it != m_readers.end())
		return it->second.get();
	auto r = std::make_unique<VideoReader>();
	if (!r->open(path))
		return nullptr;
	VideoReader *p = r.get();
	m_readers[path] = std::move(r);
	return p;
}

QImage Renderer::still(const QString &path)
{
	auto it = m_stills.find(path);
	if (it != m_stills.end())
		return it.value();
	QImage img(path);
	if (!img.isNull()) {
		// Big photos are kept at most 4K wide: plenty for any export.
		if (img.width() > 4096 || img.height() > 4096)
			img = img.scaled(4096, 4096, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		img = img.convertToFormat(img.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
	}
	m_stills.insert(path, img);
	return img;
}

QImage Renderer::mediaFrame(const Media &m, qint64 ms, int w, int h)
{
	if (m.kind == Media::Image)
		return stillAt(m.path, w, h, true);
	if (m.kind == Media::Audio)
		return {};
	VideoReader *r = reader(m.path);
	if (!r)
		return {};
	const QSize s = r->size().scaled(w, h, Qt::KeepAspectRatio);
	return r->frameAt(ms, std::max(2, s.width()), std::max(2, s.height()));
}

// The clip's own picture (before transform), graded, at pw×ph.
QImage Renderer::sourcePicture(const Project &p, const Clip &c, double ms, int pw, int ph, QRect crop)
{
	const Media *m = p.mediaById(c.mediaId);
	if (!m)
		return {};
	QImage img;
	bool alreadyCut = false;
	if (m->kind == Media::Image) {
		img = stillAt(m->path, pw, ph, false);
		if (img.isNull())
			return {};
	} else if (m->kind == Media::Video) {
		VideoReader *r = reader(m->path);
		if (!r)
			return {};
		// Media time, extended past the clip's ends for transitions (handles).
		double local = (ms - c.start) * c.speed;
		double src = c.reverse ? c.out - local : c.in + local;
		src = std::clamp(src, 0.0, double(std::max<qint64>(0, m->durationMs - 1)));
		// Cropped and enlarged (a landscape clip filling a 9:16 frame): decode at the
		// file's own size, keep the visible part, and only enlarge that.
		const QSize native = r->size();
		const QRect want = crop & QRect(0, 0, pw, ph);
		const bool cut = want.isValid() && want.size() != QSize(pw, ph) && pw > native.width() && native.width() > 0;
		const int dw = cut ? native.width() : pw, dh = cut ? native.height() : ph;
		if (c.speed < 0.99 && c.smoothSlow) {
			QImage next;
			double frac = 0;
			img = r->frameAt(src, dw, dh, &next, &frac);
			if (!next.isNull() && frac > 0.02 && frac < 0.98 && next.size() == img.size()) {
				const int f = int(frac * 256);
				(void)img.bits();
				parallelRows(img.height(), [&](int y0, int y1) {
					for (int y = y0; y < y1; ++y) {
						QRgb *a = reinterpret_cast<QRgb *>(img.scanLine(y));
						const QRgb *b = reinterpret_cast<const QRgb *>(next.constScanLine(y));
						for (int x = 0; x < img.width(); ++x)
							a[x] = qRgb((qRed(a[x]) * (256 - f) + qRed(b[x]) * f) >> 8,
								    (qGreen(a[x]) * (256 - f) + qGreen(b[x]) * f) >> 8,
								    (qBlue(a[x]) * (256 - f) + qBlue(b[x]) * f) >> 8);
					}
				});
			}
		} else {
			img = r->frameAt(src, dw, dh);
		}
		if (cut && !img.isNull()) {
			const double sx = double(img.width()) / pw, sy = double(img.height()) / ph;
			const QRect nc = QRectF(want.x() * sx, want.y() * sy, want.width() * sx, want.height() * sy).toAlignedRect() & img.rect();
			img = img.copy(nc).scaled(want.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			alreadyCut = true;
		}
	}
	if (img.isNull())
		return img;
	Window win = c.window.at(ms - c.start);
	if (!alreadyCut)
		crop &= img.rect();
	else
		crop &= QRect(0, 0, pw, ph);
	if (crop.isValid() && (alreadyCut || crop.size() != img.size())) {
		// The window stays where it was drawn on the whole picture.
		const double W = pw, H = ph;
		win.cx = (win.cx * W - crop.x()) / crop.width();
		win.cy = (win.cy * H - crop.y()) / crop.height();
		win.w *= W / crop.width();
		win.h *= H / crop.height();
		if (!alreadyCut)
			img = img.copy(crop);
	}
	m_grainSeed = quint32(ms / 40) * 2654435761u + 1;
	QImage alpha;
	if (c.key.on)
		alpha = keyMatte(img, c.key); // on the camera's own colours, spill removed
	applyGrade(img, c.grade);
	applyQualifier(img, c.qualifier);
	applyWindow(img, win);
	applyEffects(img, c.effects, qint64(ms));
	if (!alpha.isNull())
		img = withAlpha(img, alpha);
	return img;
}

QImage Renderer::nestedPicture(const Project &p, const Clip &c, double ms, int w, int h)
{
	if (m_depth > 6) // a loop that slipped through
		return {};
	const Project inner = p.withTimeline(c.sequence);
	if (inner.timelineId != c.sequence)
		return {};
	++m_depth;
	const double src = std::clamp(c.sourceAt(ms), 0.0, double(std::max<qint64>(0, inner.duration() - 1)));
	QImage img = render(inner, qint64(src), w, h);
	--m_depth;
	// The nested clip is graded like any other (a grade on the whole sequence).
	m_grainSeed = quint32(ms / 40) * 2654435761u + 1;
	applyGrade(img, c.grade);
	applyQualifier(img, c.qualifier);
	applyWindow(img, c.window.at(ms - c.start));
	applyEffects(img, c.effects, qint64(ms));
	return img;
}

QImage Renderer::clipFrame(const Project &p, const Clip &c, qint64 ms, int w, int h, bool graded)
{
	if (c.kind == "sequence") {
		if (graded)
			return nestedPicture(p, c, ms, w, h);
		Clip raw = c;
		raw.grade = Grade();
		raw.window = Window();
		raw.effects.clear();
		return nestedPicture(p, raw, ms, w, h);
	}
	if (c.kind != "media")
		return generated(p, c, ms, w, h);
	if (graded)
		return sourcePicture(p, c, ms, w, h);
	Clip raw = c;
	raw.grade = Grade();
	raw.window = Window();
	raw.effects.clear();
	return sourcePicture(p, raw, ms, w, h);
}

Renderer::Layer Renderer::clipLayer(const Project &p, const Clip &c, double ms, int w, int h)
{
	Layer out;
	const double len = c.length();
	const double local = ms - c.start;
	// Transform: start → end (eased) when animated.
	Transform xf = c.transformAt(local); // key frames, or start → end
	AnimState st;
	if (!c.animIn.isEmpty() && local < c.animInMs)
		animate(st, c.animIn, local / std::max<qint64>(1, c.animInMs), true);
	if (!c.animOut.isEmpty() && len - local < c.animOutMs)
		animate(st, c.animOut, (len - local) / std::max<qint64>(1, c.animOutMs), false);
	if (c.stab.on && !c.stab.path.isEmpty()) {
		// The measured shake, cancelled; the zoom hides the borders that move.
		// The shake is enlarged by the zoom too, so is its correction.
		const Stabilize::Point sp = c.stab.at(local);
		const double z = std::clamp(c.stab.zoom, 1.0, 1.4);
		st.dx += sp.dx * z;
		st.dy += sp.dy * z;
		st.rot += sp.rot;
		st.scale *= z;
	}
	for (const Effect &e : c.effects)
		if (e.id == "tremblement" && e.amount > 0) {
			const double t = ms / 1000.0;
			st.dx += e.amount * 0.012 * (std::sin(t * 2.1) + 0.6 * std::sin(t * 5.3 + 1.7) + 0.3 * std::sin(t * 11.1));
			st.dy += e.amount * 0.012 * (std::sin(t * 1.7 + 0.4) + 0.6 * std::sin(t * 4.1 + 2.3) + 0.3 * std::sin(t * 9.7));
			st.rot += e.amount * 0.5 * std::sin(t * 1.3);
			st.scale *= 1 + e.amount * 0.03; // no borders while shaking
		}
	const double scale = xf.scale * st.scale;
	const double opacity = clamp01(xf.opacity * st.opacity);
	const double rot = xf.rotation + st.rot;
	const double dx = (xf.x + st.dx) * w, dy = (xf.y + st.dy) * h;
	if (opacity <= 0.001 || scale <= 0.001)
		return out;

	QImage pic;
	QRect crop;
	double pw = w, ph = h;
	if (c.kind == "media") {
		const Media *m = p.mediaById(c.mediaId);
		if (!m)
			return out;
		const double sw = m->width > 0 ? m->width : w, sh = m->height > 0 ? m->height : h;
		// V1 fills the frame (cover); pictures on V2/V3 are overlays: whole (contain).
		const double cover = c.track == 0 ? std::max(w / sw, h / sh) : std::min(w / sw, h / sh);
		pw = sw * cover * scale;
		ph = sh * cover * scale;
		const int ipw = std::max(2, int(std::lround(pw))), iph = std::max(2, int(std::lround(ph)));
		// Only the part inside the frame is graded (a landscape clip in 9:16 is mostly hidden).
		if (std::abs(rot) < 0.01 && st.blur <= 0) {
			const double left = w / 2.0 + dx - pw / 2, top = h / 2.0 + dy - ph / 2;
			const QRect vis = QRectF(-left, -top, w, h).toAlignedRect() & QRect(0, 0, ipw, iph);
			if (vis.isValid() && (vis.width() < ipw || vis.height() < iph))
				crop = vis;
		}
		pic = sourcePicture(p, c, ms, ipw, iph, crop);
	} else if (c.kind == "sequence") {
		pw = w * scale;
		ph = h * scale;
		pic = nestedPicture(p, c, ms, std::max(2, int(std::lround(pw))), std::max(2, int(std::lround(ph))));
	} else {
		pic = generated(p, c, ms, w, h);
		pw = w * scale;
		ph = h * scale;
	}
	if (pic.isNull())
		return out;
	if (st.blur > 0)
		pic = blurred(pic, st.blur * w);
	const bool plain = std::abs(rot) < 0.01 && std::abs(dx) < 0.5 && std::abs(dy) < 0.5 && opacity >= 0.999;
	if (plain && pic.width() == w && pic.height() == h) {
		out.img = pic;
		out.opaque = !pic.hasAlphaChannel();
		return out;
	}
	out.img = canvasLayer(w, h);
	QPainter pa(&out.img);
	pa.setRenderHint(QPainter::SmoothPixmapTransform);
	pa.setRenderHint(QPainter::Antialiasing);
	pa.setOpacity(opacity);
	pa.translate(w / 2.0 + dx, h / 2.0 + dy);
	if (std::abs(rot) > 0.01)
		pa.rotate(rot);
	QRectF target(-pw / 2, -ph / 2, pw, ph);
	if (crop.isValid()) {
		target = QRectF(-pw / 2 + crop.x(), -ph / 2 + crop.y(), crop.width(), crop.height());
		pa.drawImage(target.topLeft(), pic);
		return out;
	}
	if (pic.width() == int(std::lround(pw)) && pic.height() == int(std::lround(ph)))
		pa.drawImage(target.topLeft(), pic);
	else
		pa.drawImage(target, pic);
	return out;
}

Renderer::Layer Renderer::trackLayer(const Project &p, int track, double ms, int w, int h)
{
	const QVector<int> idx = p.clipsOnTrack(track);
	// A transition happening now?
	for (int i : idx) {
		const Clip &b = p.clips[i];
		if (b.transition.isEmpty() || b.transitionMs <= 0)
			continue;
		const double half = b.transitionMs / 2.0;
		if (ms < b.start - half || ms >= b.start + half)
			continue;
		const double prog = (ms - (b.start - half)) / b.transitionMs;
		const int ai = p.previousOnTrack(i);
		Layer la, lb = clipLayer(p, b, ms, w, h);
		if (ai >= 0)
			la = clipLayer(p, p.clips[ai], ms, w, h);
		QImage A = la.img.isNull() ? canvasLayer(w, h) : toPremul(la.img);
		QImage B = lb.img.isNull() ? canvasLayer(w, h) : toPremul(lb.img);
		Layer out;
		out.img = transitionFrame(b.transition, A, B, prog);
		return out;
	}
	for (int i : idx) {
		const Clip &c = p.clips[i];
		if (ms >= c.start && ms < c.end())
			return clipLayer(p, c, ms, w, h);
	}
	return {};
}

// Animated subtitles (word timings): "karaoke" lights the words as they are
// said, "surligne" moves a pill under the word said, "pop" shows 2-3 big
// words at a time, the word said growing in the charte's light blue.
static void drawAnimatedSubtitle(QPainter &pa, const SubLine &s, qint64 ms, int w, int h, const QString &style)
{
	const bool tall = h > w;
	const double base = std::min(w, h);
	const bool pop = style == "pop";
	// The word being said (the last one started), -1 before the first.
	int cur = -1;
	for (int i = 0; i < s.words.size(); ++i)
		if (s.words[i].a <= ms)
			cur = i;
	int from = 0, to = int(s.words.size()) - 1;
	if (pop) { // groups of three
		const int g = std::max(0, cur) / 3;
		from = g * 3;
		to = std::min(to, from + 2);
	}
	const QFont f = font(defaultFamily(), base * (pop ? (tall ? 0.085 : 0.07) : (tall ? 0.058 : 0.046)),
			     pop ? QFont::Black : QFont::Bold);
	const QFontMetricsF fm(f);
	const double space = fm.horizontalAdvance(' ') * (pop ? 1.1 : 1.0);
	const double maxW = w * (tall ? 0.84 : 0.78);
	// Lay the words out on lines.
	struct Item {
		QString text;
		double x, y, wd;
		int index;
	};
	QVector<Item> items;
	double x = 0, y = 0, lineW = 0;
	QVector<double> lineWidths;
	QVector<int> lineStart = {0};
	for (int i = from; i <= to; ++i) {
		const QString t = pop ? s.words[i].text.toUpper() : s.words[i].text;
		const double ink = fm.horizontalAdvance(t);
		const double wd = pop ? ink * 1.3 : ink; // room for the word to grow without touching its neighbours
		if (x > 0 && x + wd > maxW) {
			lineWidths << lineW;
			lineStart << int(items.size());
			x = 0;
			y += fm.height() * 1.08;
		}
		items.push_back({t, x + (wd - ink) / 2, y, ink, i});
		x += wd + space;
		lineW = x - space;
	}
	lineWidths << lineW;
	const double blockH = y + fm.height();
	const double bottom = h * (tall ? (pop ? 0.70 : 0.78) : 0.90);
	const double top = bottom - blockH;
	// Centre each line.
	for (int l = 0; l < lineStart.size(); ++l) {
		const int end = l + 1 < lineStart.size() ? lineStart[l + 1] : int(items.size());
		const double off = (w - lineWidths[l]) / 2;
		for (int k = lineStart[l]; k < end; ++k)
			items[k].x += off;
	}
	// The group arrives: a short rise and fade.
	double enter = 1;
	if (pop && from < s.words.size())
		enter = std::clamp((ms - s.words[from].a) / 140.0, 0.0, 1.0);
	pa.save();
	pa.setOpacity(0.25 + 0.75 * enter);
	pa.translate(0, (1 - enter) * base * 0.02);
	const QColor accent(126, 166, 255);
	for (const Item &it : std::as_const(items)) {
		const bool said = it.index <= cur;
		const bool now = it.index == cur;
		const double baseline = top + it.y + fm.ascent();
		if (style == "surligne" && now) {
			QPainterPath pill;
			pill.addRoundedRect(QRectF(it.x - base * 0.012, top + it.y - base * 0.004, it.wd + base * 0.024,
						   fm.height() + base * 0.008),
					    base * 0.014, base * 0.014);
			pa.fillPath(pill, QColor(42, 91, 215));
		}
		double sc = 1;
		if (pop && now)
			sc = 1.0 + 0.22 * (1 - std::clamp((ms - s.words[it.index].a) / 180.0, 0.0, 1.0)) + 0.06;
		QPainterPath tp;
		tp.addText(0, 0, f, it.text);
		QTransform tr;
		tr.translate(it.x + it.wd / 2, baseline - fm.ascent() / 2.6);
		tr.scale(sc, sc);
		tr.translate(-it.wd / 2, fm.ascent() / 2.6);
		tp = tr.map(tp);
		pa.setPen(QPen(QColor(0, 0, 0, 210), base * (pop ? 0.011 : 0.007), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		pa.setBrush(Qt::NoBrush);
		if (style != "surligne" || !now)
			pa.drawPath(tp);
		QColor fill = Qt::white;
		if (style == "karaoke")
			fill = said ? QColor(Qt::white) : QColor(255, 255, 255, 120);
		else if (pop && now)
			fill = accent;
		pa.fillPath(tp, fill);
	}
	pa.restore();
}

QImage Renderer::render(const Project &p, qint64 ms, int w, int h)
{
	QImage canvas(w, h, QImage::Format_RGB32);
	canvas.fill(Qt::black);
	bool first = true;
	int tracks = p.videoTracks;
	for (const Clip &c : p.clips)
		if (isVideoTrack(c.track))
			tracks = std::max(tracks, c.track + 1);
	for (int t = 0; t < tracks; ++t) {
		Layer l = trackLayer(p, t, double(ms), w, h);
		if (l.img.isNull())
			continue;
		if (first && l.opaque && l.img.size() == canvas.size()) {
			canvas = l.img.format() == QImage::Format_RGB32 ? l.img : l.img.convertToFormat(QImage::Format_RGB32);
		} else {
			if (canvas.format() != QImage::Format_RGB32)
				canvas = canvas.convertToFormat(QImage::Format_RGB32);
			QPainter pa(&canvas);
			pa.drawImage(0, 0, l.img);
		}
		first = false;
	}
	// Burned subtitles (once, on the outer timeline).
	if (p.burnSubtitles && m_depth == 0) {
		for (const SubLine &s : p.subtitles) {
			if (ms < s.a || ms >= s.b || s.text.trimmed().isEmpty())
				continue;
			canvas.detach();
			QPainter pa(&canvas);
			pa.setRenderHint(QPainter::Antialiasing);
			pa.setRenderHint(QPainter::TextAntialiasing);
			if (animatedSubtitleStyle(p.subtitleStyle)) {
				SubLine line = s;
				if (line.words.isEmpty()) // lines without timings: share the line out
					line.words = wordsFromLines({SubLine{s.a, s.b, s.text, {}}});
				drawAnimatedSubtitle(pa, line, ms, w, h, p.subtitleStyle);
				continue;
			}
			const double base = std::min(w, h);
			const QFont f = font(defaultFamily(), base * (h > w ? 0.055 : 0.045), QFont::DemiBold);
			pa.setFont(f);
			const QRectF box(w * 0.08, 0, w * 0.84, h);
			QRectF br = pa.boundingRect(box, Qt::AlignHCenter | Qt::TextWordWrap, s.text);
			const double bottom = h * (h > w ? 0.78 : 0.90);
			br.moveBottom(bottom);
			br.moveLeft((w - br.width()) / 2);
			if (p.subtitleStyle == "bandeau") {
				QPainterPath path;
				path.addRoundedRect(br.adjusted(-base * 0.02, -base * 0.01, base * 0.02, base * 0.01), base * 0.012, base * 0.012);
				pa.fillPath(path, QColor(7, 11, 36, 200));
				pa.setPen(Qt::white);
			} else {
				pa.setPen(QPen(QColor(0, 0, 0, 200), base * 0.006));
				QPainterPath tp;
				tp.addText(0, 0, f, QString()); // outline drawn by offsets below
				for (int k = 0; k < 8; ++k) {
					const double a = k * M_PI / 4;
					pa.setPen(QColor(0, 0, 0, 170));
					pa.drawText(br.translated(std::cos(a) * base * 0.003, std::sin(a) * base * 0.003),
						    Qt::AlignHCenter | Qt::TextWordWrap, s.text);
				}
				pa.setPen(Qt::white);
			}
			pa.drawText(br, Qt::AlignHCenter | Qt::TextWordWrap, s.text);
		}
	}
	return canvas;
}

// --- Generated clips: titles, intros, colour plates ---------------------------------------

QImage Renderer::generated(const Project &p, const Clip &c, double ms, int w, int h)
{
	QImage img = canvasLayer(w, h);
	QPainter pa(&img);
	pa.setRenderHint(QPainter::Antialiasing);
	pa.setRenderHint(QPainter::TextAntialiasing);
	pa.setRenderHint(QPainter::SmoothPixmapTransform);
	const double len = std::max<qint64>(1, c.length());
	const double t = std::clamp(ms - c.start, 0.0, len);
	const double pr = t / len;
	const double base = std::min(w, h);
	const QColor c1(c.color), c2(c.color2), tc(c.textColor);
	const QString title = c.text, sub = c.subtext;

	auto fadeInOut = [&](double inMs, double outMs) {
		return smooth(0, inMs, t) * smooth(len, len - outMs, t);
	};

	if (c.kind == "couleur") {
		if (c.style == "degrade") {
			QLinearGradient g(0, 0, w, h);
			g.setColorAt(0, c1);
			g.setColorAt(1, c2);
			pa.fillRect(img.rect(), g);
		} else {
			pa.fillRect(img.rect(), c1);
		}
		return img;
	}

	if (c.kind == "titre") {
		const QString s = c.style.isEmpty() ? QStringLiteral("cinema") : c.style;
		if (s == "cinema") {
			const double a = fadeInOut(700, 600);
			const double spacing = 8 + 22 * easeOut(pr * 1.3);
			QFont f = font("Sora", base * 0.075, QFont::Light);
			f.setLetterSpacing(QFont::PercentageSpacing, 100 + spacing);
			pa.setFont(f);
			QColor col = tc;
			col.setAlphaF(a);
			pa.setPen(col);
			pa.drawText(QRectF(0, h * 0.38, w, h * 0.16), Qt::AlignCenter, title.toUpper());
			QFont f2 = font(defaultFamily(), base * 0.028, QFont::Medium);
			f2.setLetterSpacing(QFont::PercentageSpacing, 140);
			pa.setFont(f2);
			col.setAlphaF(a * smooth(400, 1100, t) * 0.85);
			pa.setPen(col);
			pa.drawText(QRectF(0, h * 0.53, w, h * 0.08), Qt::AlignCenter, sub.toUpper());
		} else if (s == "bandeau" || s == "pastille") {
			const double in = easeOut(t / 650.0), out = easeOut((len - t) / 450.0);
			const double k = std::min(in, out);
			const QFont f = font("Sora", base * 0.05, QFont::DemiBold);
			const QFont f2 = font(defaultFamily(), base * 0.03, QFont::Medium);
			const double tw = std::max(QFontMetricsF(f).horizontalAdvance(title), QFontMetricsF(f2).horizontalAdvance(sub));
			const double bh = base * (sub.isEmpty() ? 0.09 : 0.15);
			const double bw = tw + base * 0.12;
			const double x0 = w * 0.06, y0 = h * (h > w ? 0.70 : 0.74);
			QRectF band(x0 - (1 - k) * (bw + x0), y0, bw, bh);
			QPainterPath path;
			if (s == "pastille")
				path.addRoundedRect(band, bh / 2, bh / 2);
			else {
				path.moveTo(band.topLeft());
				path.lineTo(band.topRight() + QPointF(bh * 0.35, 0));
				path.lineTo(band.bottomRight());
				path.lineTo(band.bottomLeft());
				path.closeSubpath();
			}
			QLinearGradient g(band.topLeft(), band.topRight());
			g.setColorAt(0, c1);
			g.setColorAt(1, c2);
			pa.fillPath(path, g);
			pa.setPen(tc);
			pa.setFont(f);
			const double tx = band.left() + base * 0.05 + (1 - smooth(200, 800, t)) * base * 0.03;
			QColor col = tc;
			col.setAlphaF(smooth(200, 700, t) * out);
			pa.setPen(col);
			pa.drawText(QRectF(tx, band.top(), band.width(), sub.isEmpty() ? bh : bh * 0.58),
				    Qt::AlignLeft | Qt::AlignVCenter, title);
			if (!sub.isEmpty()) {
				pa.setFont(f2);
				col.setAlphaF(smooth(400, 900, t) * out * 0.85);
				pa.setPen(col);
				pa.drawText(QRectF(tx, band.top() + bh * 0.5, band.width(), bh * 0.42), Qt::AlignLeft | Qt::AlignTop, sub);
			}
		} else if (s == "machine") {
			const int n = int(std::floor(title.size() * smooth(0, std::max(500.0, len * 0.55), t)));
			const QFont f = font("Courier New", base * 0.055, QFont::Bold);
			pa.setFont(f);
			QColor col = tc;
			col.setAlphaF(smooth(len, len - 400, t));
			pa.setPen(col);
			QString shown = title.left(n);
			if (int(t / 450) % 2 == 0 || n < title.size())
				shown += QChar(0x258C);
			pa.drawText(QRectF(w * 0.08, 0, w * 0.84, h), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, shown);
		} else if (s == "grand") {
			const double a = fadeInOut(500, 500);
			pa.translate(w / 2.0, h / 2.0);
			pa.scale(0.85 + 0.15 * easeOut(t / 900.0), 0.85 + 0.15 * easeOut(t / 900.0));
			QFont f = font("Sora", base * 0.13, QFont::Bold);
			pa.setFont(f);
			QColor col = tc;
			col.setAlphaF(a);
			pa.setPen(col);
			pa.drawText(QRectF(-w / 2.0, -h * 0.2, w, h * 0.3), Qt::AlignCenter | Qt::TextWordWrap, title);
			pa.setFont(font(defaultFamily(), base * 0.035, QFont::Medium));
			col.setAlphaF(a * 0.85);
			pa.setPen(col);
			pa.drawText(QRectF(-w / 2.0, h * 0.1, w, h * 0.1), Qt::AlignCenter, sub);
		} else if (s == "chapitre") {
			const double a = fadeInOut(500, 500);
			QColor col = tc;
			col.setAlphaF(a * 0.8);
			pa.setPen(col);
			QFont f2 = font(defaultFamily(), base * 0.03, QFont::DemiBold);
			f2.setLetterSpacing(QFont::PercentageSpacing, 160);
			pa.setFont(f2);
			pa.drawText(QRectF(0, h * 0.34, w, h * 0.06), Qt::AlignCenter, sub.toUpper());
			col.setAlphaF(a);
			pa.setPen(col);
			pa.setFont(font("Sora", base * 0.085, QFont::DemiBold));
			pa.drawText(QRectF(0, h * 0.41, w, h * 0.14), Qt::AlignCenter, title);
			const double lw = w * 0.18 * easeOut((t - 300) / 700.0);
			QLinearGradient g(w / 2.0 - lw, 0, w / 2.0 + lw, 0);
			g.setColorAt(0, QColor(0, 0, 0, 0));
			g.setColorAt(0.5, c2);
			g.setColorAt(1, QColor(0, 0, 0, 0));
			pa.fillRect(QRectF(w / 2.0 - lw, h * 0.57, lw * 2, base * 0.006), g);
		} else if (s == "citation") {
			const double a = fadeInOut(700, 600);
			QColor q = c2;
			q.setAlphaF(a * 0.7);
			pa.setPen(q);
			pa.setFont(font("Sora", base * 0.25, QFont::Bold));
			pa.drawText(QRectF(w * 0.08, h * 0.12, w * 0.3, h * 0.3), Qt::AlignLeft | Qt::AlignTop, QStringLiteral("“"));
			QColor col = tc;
			col.setAlphaF(a);
			pa.setPen(col);
			QFont f = font("Sora", base * 0.055, QFont::Light);
			f.setItalic(true);
			pa.setFont(f);
			pa.drawText(QRectF(w * 0.14, h * 0.3, w * 0.72, h * 0.36), Qt::AlignCenter | Qt::TextWordWrap, title);
			pa.setFont(font(defaultFamily(), base * 0.03, QFont::DemiBold));
			col.setAlphaF(a * smooth(600, 1300, t));
			pa.setPen(col);
			pa.drawText(QRectF(w * 0.14, h * 0.68, w * 0.72, h * 0.06), Qt::AlignCenter, sub.isEmpty() ? QString() : "— " + sub);
		} else if (s == "generique") {
			const QStringList lines = (title + "\n\n" + sub).split('\n');
			const double lh = base * 0.06;
			const double total = lines.size() * lh + h;
			const double y = h - total * pr;
			for (int i = 0; i < lines.size(); ++i) {
				const bool head = i == 0;
				pa.setFont(font(head ? "Sora" : defaultFamily(), base * (head ? 0.055 : 0.035), head ? QFont::DemiBold : QFont::Normal));
				pa.setPen(tc);
				pa.drawText(QRectF(0, y + i * lh, w, lh), Qt::AlignCenter, lines[i]);
			}
		}
		return img;
	}

	if (c.kind == "intro") {
		const QString s = c.style.isEmpty() ? QStringLiteral("logo_lumiere") : c.style;
		QImage logo;
		if (const Media *m = p.mediaById(c.mediaId); m && m->kind == Media::Image)
			logo = still(m->path);
		if (logo.isNull())
			logo = QImage(":/images/logo_bleu_texteblanc_capsule.png");
		const double out = smooth(len, len - 500, t);
		auto drawLogo = [&](double cx, double cy, double height, double alpha) {
			if (logo.isNull() || alpha <= 0)
				return;
			const double lw = height * logo.width() / std::max(1, logo.height());
			pa.setOpacity(alpha);
			pa.drawImage(QRectF(cx - lw / 2, cy - height / 2, lw, height), logo);
			pa.setOpacity(1);
		};
		auto drawTitles = [&](double y, double alpha, double rise) {
			QColor col = tc;
			col.setAlphaF(clamp01(alpha));
			pa.setPen(col);
			QFont f = font("Sora", base * 0.07, QFont::DemiBold);
			pa.setFont(f);
			pa.drawText(QRectF(0, y + rise, w, base * 0.1), Qt::AlignCenter, title);
			QFont f2 = font(defaultFamily(), base * 0.03, QFont::Medium);
			f2.setLetterSpacing(QFont::PercentageSpacing, 130);
			pa.setFont(f2);
			col.setAlphaF(clamp01(alpha) * 0.8);
			pa.setPen(col);
			pa.drawText(QRectF(0, y + base * 0.1 + rise * 1.4, w, base * 0.06), Qt::AlignCenter, sub.toUpper());
		};
		if (s == "logo_lumiere") {
			pa.fillRect(img.rect(), QColor(4, 7, 26));
			const double sweep = -0.3 + 1.6 * easeInOut(pr * 1.2);
			QRadialGradient g(w * sweep, h * 0.4, base * 0.9);
			QColor l = c2;
			l.setAlpha(150);
			g.setColorAt(0, l);
			g.setColorAt(1, QColor(0, 0, 0, 0));
			pa.fillRect(img.rect(), g);
			drawLogo(w / 2.0, h * 0.40, base * 0.16 * (0.92 + 0.08 * easeOut(t / 1500.0)), smooth(300, 1300, t) * out);
			drawTitles(h * 0.53, smooth(900, 1700, t) * out, (1 - easeOut((t - 900) / 800.0)) * base * 0.03);
		} else if (s == "titre_cinema") {
			pa.fillRect(img.rect(), Qt::black);
			const double bars = h * 0.12 * easeInOut(t / 900.0);
			QFont f = font("Sora", base * 0.075, QFont::Light);
			f.setLetterSpacing(QFont::PercentageSpacing, 110 + 40 * easeOut(pr));
			pa.setFont(f);
			QColor col = tc;
			col.setAlphaF(smooth(500, 1500, t) * out);
			pa.setPen(col);
			pa.drawText(QRectF(0, h * 0.40, w, h * 0.14), Qt::AlignCenter, title.toUpper());
			QFont f2 = font(defaultFamily(), base * 0.026, QFont::Medium);
			f2.setLetterSpacing(QFont::PercentageSpacing, 200);
			pa.setFont(f2);
			col.setAlphaF(smooth(1200, 2000, t) * out * 0.8);
			pa.setPen(col);
			pa.drawText(QRectF(0, h * 0.55, w, h * 0.06), Qt::AlignCenter, sub.toUpper());
			drawLogo(w / 2.0, h * 0.30, base * 0.06, smooth(1500, 2300, t) * out * 0.9);
			pa.fillRect(QRectF(0, 0, w, bars), QColor(0, 0, 0));
			pa.fillRect(QRectF(0, h - bars, w, bars), QColor(0, 0, 0));
		} else if (s == "degrade") {
			const double a = t / 1000.0 * 0.4;
			QLinearGradient g(w / 2.0 - std::cos(a) * w, h / 2.0 - std::sin(a) * h, w / 2.0 + std::cos(a) * w,
					  h / 2.0 + std::sin(a) * h);
			g.setColorAt(0, c1);
			g.setColorAt(0.55, c2);
			g.setColorAt(1, c1.darker(160));
			pa.fillRect(img.rect(), g);
			drawLogo(w / 2.0, h * 0.36, base * 0.12, smooth(200, 900, t) * out);
			drawTitles(h * 0.50, smooth(600, 1300, t) * out, (1 - easeOut((t - 600) / 700.0)) * base * 0.06);
		} else if (s == "rideau") {
			pa.fillRect(img.rect(), QColor(6, 9, 30));
			drawLogo(w / 2.0, h * 0.38, base * 0.12, out);
			drawTitles(h * 0.51, out, 0);
			const double open = easeInOut((t - 400) / 1400.0);
			QLinearGradient g(0, 0, 0, h);
			g.setColorAt(0, c2);
			g.setColorAt(1, c1);
			pa.fillRect(QRectF(0, 0, w / 2.0 * (1 - open), h), g);
			pa.fillRect(QRectF(w - w / 2.0 * (1 - open), 0, w / 2.0 * (1 - open), h), g);
		} else if (s == "compte") {
			pa.fillRect(img.rect(), QColor(8, 10, 22));
			const double countMs = std::min(3000.0, len * 0.6);
			if (t < countMs) {
				const int n = 3 - int(t / (countMs / 3));
				const double f = std::fmod(t, countMs / 3) / (countMs / 3);
				const double r = base * 0.22;
				QPen ring(c2, base * 0.012);
				pa.setPen(QPen(QColor(255, 255, 255, 40), base * 0.004));
				pa.drawEllipse(QPointF(w / 2.0, h / 2.0), r, r);
				pa.setPen(ring);
				pa.drawArc(QRectF(w / 2.0 - r, h / 2.0 - r, r * 2, r * 2), 90 * 16, int(-360 * 16 * f));
				pa.setFont(font("Sora", base * 0.2, QFont::Bold));
				pa.setPen(tc);
				pa.drawText(QRectF(0, 0, w, h), Qt::AlignCenter, QString::number(std::max(1, n)));
			} else {
				const double tt = t - countMs;
				drawLogo(w / 2.0, h * 0.38, base * 0.12, smooth(0, 500, tt) * out);
				drawTitles(h * 0.51, smooth(200, 800, tt) * out, (1 - easeOut(tt / 700.0)) * base * 0.04);
			}
		} else if (s == "lignes") {
			pa.fillRect(img.rect(), QColor(5, 8, 28));
			const double k = easeInOut(t / 1400.0);
			QPen pen(c2, base * 0.004);
			pa.setPen(pen);
			for (int i = 0; i < 6; ++i) {
				const double yy = h * (0.2 + 0.12 * i);
				const double x1 = (i % 2 ? w * (1 - k) : -w * 0.1), x2 = (i % 2 ? w * 1.1 : w * k);
				QColor lc = i % 2 ? c2 : c1.lighter(180);
				lc.setAlphaF(0.55 * out);
				pa.setPen(QPen(lc, base * 0.003));
				pa.drawLine(QPointF(x1, yy), QPointF(x2, yy));
			}
			drawLogo(w / 2.0, h * 0.38, base * 0.12, smooth(900, 1600, t) * out);
			drawTitles(h * 0.51, smooth(1200, 1900, t) * out, 0);
		}
		return img;
	}
	return img;
}

// --- Transitions -----------------------------------------------------------------------

QImage transitionFrame(const QString &id, const QImage &a, const QImage &b, double prog)
{
	const int w = a.width(), h = a.height();
	const double p = clamp01(prog);
	const double e = easeInOut(p);
	QImage out = canvasLayer(w, h);
	QPainter pa(&out);
	pa.setRenderHint(QPainter::Antialiasing);
	pa.setRenderHint(QPainter::SmoothPixmapTransform);

	auto drawWithClip = [&](const QPainterPath &clipB) {
		pa.drawImage(0, 0, a);
		pa.setClipPath(clipB);
		pa.drawImage(0, 0, b);
		pa.setClipping(false);
	};

	if (id == "fondu" || id.isEmpty()) {
		pa.drawImage(0, 0, a);
		pa.setOpacity(e);
		pa.drawImage(0, 0, b);
	} else if (id == "fondu_noir" || id == "fondu_blanc") {
		const QColor col = id == "fondu_noir" ? Qt::black : Qt::white;
		pa.fillRect(out.rect(), col);
		if (p < 0.5) {
			pa.setOpacity(1 - easeInOut(p * 2));
			pa.drawImage(0, 0, a);
		} else {
			pa.setOpacity(easeInOut((p - 0.5) * 2));
			pa.drawImage(0, 0, b);
		}
	} else if (id == "flash") {
		pa.drawImage(0, 0, a);
		pa.setOpacity(smooth(0.35, 0.55, p));
		pa.drawImage(0, 0, b);
		pa.setOpacity(1);
		const double f = std::exp(-std::pow((p - 0.5) / 0.14, 2));
		pa.setCompositionMode(QPainter::CompositionMode_Plus);
		pa.fillRect(out.rect(), QColor(255, 250, 240, int(235 * f)));
	} else if (id == "brulure") {
		pa.drawImage(0, 0, a);
		pa.setOpacity(smooth(0.3, 0.75, p));
		pa.drawImage(0, 0, b);
		pa.setOpacity(1);
		const double f = std::sin(p * M_PI);
		pa.setCompositionMode(QPainter::CompositionMode_Screen);
		QRadialGradient g(w * (0.2 + 0.6 * p), h * 0.5, std::max(w, h) * 0.8);
		g.setColorAt(0, QColor(255, 230, 170, int(255 * f)));
		g.setColorAt(0.35, QColor(255, 120, 30, int(200 * f)));
		g.setColorAt(0.75, QColor(160, 20, 0, int(110 * f)));
		g.setColorAt(1, QColor(0, 0, 0, 0));
		pa.fillRect(out.rect(), g);
	} else if (id == "flou") {
		const double r = std::sin(p * M_PI) * w * 0.02;
		const QImage ba = Renderer::blurred(a, r), bb = Renderer::blurred(b, r);
		pa.drawImage(0, 0, ba);
		pa.setOpacity(e);
		pa.drawImage(0, 0, bb);
	} else if (id == "zoom_avant" || id == "zoom_arriere") {
		const bool in = id == "zoom_avant";
		const double sa = in ? 1 + 0.6 * e : 1 - 0.3 * e;
		const double sb = in ? 0.7 + 0.3 * e : 1.5 - 0.5 * e;
		auto drawScaled = [&](const QImage &img, double s, double op) {
			pa.save();
			pa.setOpacity(op);
			pa.translate(w / 2.0, h / 2.0);
			pa.scale(s, s);
			pa.drawImage(QPointF(-w / 2.0, -h / 2.0), img);
			pa.restore();
		};
		drawScaled(a, sa, 1 - smooth(0.3, 0.7, p));
		drawScaled(b, sb, smooth(0.3, 0.7, p));
	} else if (id.startsWith("volet_")) {
		QPainterPath path;
		if (id == "volet_gauche")
			path.addRect(QRectF(w * (1 - e), 0, w * e + 1, h));
		else if (id == "volet_droite")
			path.addRect(QRectF(0, 0, w * e, h));
		else if (id == "volet_haut")
			path.addRect(QRectF(0, h * (1 - e), w, h * e + 1));
		else
			path.addRect(QRectF(0, 0, w, h * e));
		drawWithClip(path);
	} else if (id == "diagonale") {
		QPainterPath path;
		const double d = (w + h) * e;
		path.moveTo(0, 0);
		path.lineTo(d, 0);
		path.lineTo(0, d);
		path.closeSubpath();
		drawWithClip(path);
	} else if (id.startsWith("glisser_")) {
		pa.drawImage(0, 0, a);
		QPointF off;
		if (id == "glisser_gauche")
			off = QPointF(w * (1 - e), 0);
		else if (id == "glisser_droite")
			off = QPointF(-w * (1 - e), 0);
		else
			off = QPointF(0, h * (1 - e));
		pa.drawImage(off, b);
	} else if (id.startsWith("pousser_")) {
		QPointF da, db;
		if (id == "pousser_gauche")
			da = QPointF(-w * e, 0), db = QPointF(w * (1 - e), 0);
		else if (id == "pousser_droite")
			da = QPointF(w * e, 0), db = QPointF(-w * (1 - e), 0);
		else
			da = QPointF(0, -h * e), db = QPointF(0, h * (1 - e));
		pa.drawImage(da, a);
		pa.drawImage(db, b);
	} else if (id == "iris") {
		QPainterPath path;
		const double r = std::hypot(w, h) / 2 * e;
		path.addEllipse(QPointF(w / 2.0, h / 2.0), r, r);
		drawWithClip(path);
	} else if (id == "losange") {
		QPainterPath path;
		const double r = (w + h) / 2.0 * e;
		const QPointF c(w / 2.0, h / 2.0);
		path.moveTo(c + QPointF(0, -r));
		path.lineTo(c + QPointF(r, 0));
		path.lineTo(c + QPointF(0, r));
		path.lineTo(c + QPointF(-r, 0));
		path.closeSubpath();
		drawWithClip(path);
	} else if (id == "rideau") {
		QPainterPath path;
		path.addRect(QRectF(w / 2.0 * (1 - e), 0, w * e, h));
		drawWithClip(path);
	} else if (id == "store") {
		QPainterPath path;
		const int n = 10;
		const double sh = double(h) / n;
		for (int i = 0; i < n; ++i)
			path.addRect(QRectF(0, i * sh, w, sh * e + 0.5));
		drawWithClip(path);
	} else if (id == "horloge") {
		QPainterPath path;
		const QPointF c(w / 2.0, h / 2.0);
		const double r = std::hypot(w, h);
		path.moveTo(c);
		path.arcTo(QRectF(c.x() - r, c.y() - r, r * 2, r * 2), 90, -360 * e);
		path.closeSubpath();
		drawWithClip(path);
	} else if (id == "tourbillon") {
		pa.save();
		pa.translate(w / 2.0, h / 2.0);
		if (p < 0.5) {
			const double k = easeInOut(p * 2);
			pa.rotate(k * 180);
			pa.scale(1 - 0.6 * k, 1 - 0.6 * k);
			pa.setOpacity(1 - 0.5 * k);
			pa.drawImage(QPointF(-w / 2.0, -h / 2.0), a);
		} else {
			const double k = easeInOut((p - 0.5) * 2);
			pa.rotate(-180 + k * 180);
			pa.scale(0.4 + 0.6 * k, 0.4 + 0.6 * k);
			pa.setOpacity(0.5 + 0.5 * k);
			pa.drawImage(QPointF(-w / 2.0, -h / 2.0), b);
		}
		pa.restore();
	} else if (id == "dissolution") {
		pa.end();
		out = a.copy();
		(void)out.bits();
		const int cell = std::max(2, w / 240);
		parallelRows(h, [&](int y0, int y1) {
			for (int y = y0; y < y1; ++y) {
				QRgb *o = reinterpret_cast<QRgb *>(out.scanLine(y));
				const QRgb *bl = reinterpret_cast<const QRgb *>(b.constScanLine(y));
				for (int x = 0; x < w; ++x) {
					const double n = (hash32(quint32(x / cell) * 92837111u ^ quint32(y / cell) * 689287499u) & 1023) / 1023.0;
					if (n < e)
						o[x] = bl[x];
				}
			}
		});
		return out;
	} else {
		pa.drawImage(0, 0, a);
		pa.setOpacity(e);
		pa.drawImage(0, 0, b);
	}
	return out;
}

// --- Audio mix -------------------------------------------------------------------------

AudioMix::AudioMix() = default;
AudioMix::~AudioMix() = default;

AudioReader *AudioMix::reader(const QString &clipId, const QString &path)
{
	auto it = m_readers.find(clipId);
	if (it != m_readers.end())
		return it->second.get();
	auto r = std::make_unique<AudioReader>();
	if (!r->open(path))
		r.reset();
	AudioReader *p = r.get();
	m_readers[clipId] = std::move(r);
	return p;
}

float AudioMix::trackPeak(int track) const
{
	const int i = track - kA1;
	return i >= 0 && i < int(m_peak.size()) ? m_peak[i].load(std::memory_order_relaxed) : 0.f;
}

void AudioMix::mix(const Project &p, qint64 startMs, int frames, float *out)
{
	std::fill(out, out + frames * 2, 0.f);
	std::vector<float> tmp(frames * 2);
	const double frameMs = 1000.0 / 48000.0;
	const double endMs = startMs + frames * frameMs;
	// A jump (seek, new play) starts the filters afresh.
	if (std::abs(startMs - m_nextMs) > 30) {
		for (auto &f : m_clipFx)
			f.second->reset();
		for (auto &f : m_trackFx)
			f.second->reset();
		m_voiceEnv = 0, m_duck = 1;
	}
	m_nextMs = qint64(std::llround(endMs));
	std::map<int, std::vector<float>> bus;
	for (const Clip &c : p.clips) {
		if (!isAudioTrack(c.track) || c.muted || (c.volume <= 0 && c.keys.isEmpty()) || c.end() <= startMs || c.start >= endMs)
			continue;
		// Part of this block the clip covers.
		const int f0 = std::max(0, int(std::ceil((c.start - startMs) / frameMs)));
		const int f1 = std::min(frames, int(std::floor((c.end() - startMs) / frameMs)));
		if (f1 <= f0)
			continue;
		const double t0 = startMs + f0 * frameMs;
		const double src = c.sourceAt(t0);
		if (c.kind == "sequence") {
			// A nested timeline: its own mix, at its own time.
			if (m_depth > 6)
				continue;
			const Project inner = p.withTimeline(c.sequence);
			if (inner.timelineId != c.sequence)
				continue;
			auto &mx = m_nested[c.id];
			if (!mx)
				mx = std::make_unique<AudioMix>();
			mx->m_depth = m_depth + 1;
			mx->mix(inner, qint64(std::llround(src)), f1 - f0, tmp.data());
		} else {
			const Media *m = p.mediaById(c.mediaId);
			if (!m || m->kind == Media::Image)
				continue;
			AudioReader *r = reader(c.id, m->path);
			if (!r)
				continue;
			r->read(src, f1 - f0, c.speed, c.reverse, tmp.data());
		}
		if (!c.fx.isNeutral()) {
			auto &fx = m_clipFx[c.id];
			if (!fx)
				fx = std::make_unique<FxChain>();
			fx->process(c.fx, tmp.data(), f1 - f0);
		}
		std::vector<float> &b = bus[c.track];
		if (b.empty())
			b.assign(frames * 2, 0.f);
		const double len = c.length();
		for (int i = 0; i < f1 - f0; ++i) {
			const double local = t0 + i * frameMs - c.start;
			double g = c.keys.isEmpty() ? c.volume : c.volumeAt(local);
			if (c.fadeIn > 0 && local < c.fadeIn)
				g *= local / c.fadeIn;
			if (c.fadeOut > 0 && len - local < c.fadeOut)
				g *= std::max(0.0, (len - local) / c.fadeOut);
			b[(f0 + i) * 2] += float(tmp[i * 2] * g);
			b[(f0 + i) * 2 + 1] += float(tmp[i * 2 + 1] * g);
		}
	}
	if (m_depth > 0) {
		// Inside a nested timeline: the plain sum; the outer mixer does the rest.
		for (const auto &kv : bus)
			for (int i = 0; i < frames * 2; ++i)
				out[i] += kv.second[i];
		return;
	}
	// Tracks: voice cleaning, fader, pan, mute and solo.
	bool anySolo = false;
	for (auto it = p.mixer.cbegin(); it != p.mixer.cend(); ++it)
		anySolo |= it.value().solo;
	for (auto &pk : m_peak)
		pk.store(0.f, std::memory_order_relaxed);
	std::vector<float> voice(frames, 0.f);
	bool hasMusic = false;
	for (auto &kv : bus) {
		const int t = kv.first;
		std::vector<float> &b = kv.second;
		const TrackMix tm = p.trackMix(t);
		if (tm.mute || (anySolo && !tm.solo)) {
			std::fill(b.begin(), b.end(), 0.f);
			continue;
		}
		if (!tm.fx.isNeutral()) {
			auto &fx = m_trackFx[t];
			if (!fx)
				fx = std::make_unique<FxChain>();
			fx->process(tm.fx, b.data(), frames);
		}
		const double g = dbToGain(std::clamp(tm.gainDb, -60.0, 12.0)) * (tm.gainDb <= -60 ? 0 : 1);
		const double a = (std::clamp(tm.pan, -1.0, 1.0) + 1) * M_PI / 4;
		const float gl = float(g * std::cos(a) * M_SQRT2), gr = float(g * std::sin(a) * M_SQRT2);
		float pk = 0;
		const bool isVoice = p.trackRole(t) == "voix";
		hasMusic |= p.trackRole(t) == "musique";
		for (int i = 0; i < frames; ++i) {
			b[i * 2] *= gl;
			b[i * 2 + 1] *= gr;
			const float m = std::max(std::abs(b[i * 2]), std::abs(b[i * 2 + 1]));
			pk = std::max(pk, m);
			if (isVoice)
				voice[i] = std::max(voice[i], m);
		}
		const int idx = t - kA1;
		if (idx >= 0 && idx < int(m_peak.size()))
			m_peak[idx].store(pk, std::memory_order_relaxed);
	}
	// Ducking: the music bows down while someone speaks.
	const bool duck = p.master.duck && hasMusic;
	const double duckTo = dbToGain(std::clamp(p.master.duckDb, -30.0, 0.0));
	const double vA = std::exp(-1.0 / (48.0 * 5)), vR = std::exp(-1.0 / (48.0 * 120));
	const double dDown = std::exp(-1.0 / (48.0 * 120)), dUp = std::exp(-1.0 / (48.0 * 400));
	std::vector<float> duckG(frames, 1.f);
	if (duck)
		for (int i = 0; i < frames; ++i) {
			const double v = voice[i];
			m_voiceEnv = v > m_voiceEnv ? vA * m_voiceEnv + (1 - vA) * v : vR * m_voiceEnv + (1 - vR) * v;
			const double want = m_voiceEnv > 0.02 ? duckTo : 1.0;
			m_duck = want < m_duck ? dDown * m_duck + (1 - dDown) * want : dUp * m_duck + (1 - dUp) * want;
			duckG[i] = float(m_duck);
		}
	m_duckOut.store(float(m_duck), std::memory_order_relaxed);
	for (auto &kv : bus) {
		const bool music = duck && p.trackRole(kv.first) == "musique";
		for (int i = 0; i < frames; ++i) {
			const float g = music ? duckG[i] : 1.f;
			out[i * 2] += kv.second[i * 2] * g;
			out[i * 2 + 1] += kv.second[i * 2 + 1] * g;
		}
	}
	// Master: loudness gain, then a soft limiter (no harsh clipping).
	const float mg = float(dbToGain(std::clamp(p.master.gainDb, -30.0, 30.0)));
	float mp[2] = {0, 0};
	for (int i = 0; i < frames * 2; ++i) {
		float v = out[i] * mg;
		if (m_limiter && std::abs(v) >= 0.9f)
			v = std::copysign(0.9f + 0.1f * std::tanh((std::abs(v) - 0.9f) / 0.1f), v);
		out[i] = v;
		mp[i & 1] = std::max(mp[i & 1], std::abs(v));
	}
	m_masterPeak[0].store(mp[0], std::memory_order_relaxed);
	m_masterPeak[1].store(mp[1], std::memory_order_relaxed);
}

} // namespace edit
