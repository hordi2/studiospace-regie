#include "facefind.h"
#include <QPointF>
#include <algorithm>
#include <cmath>
#include <vector>

namespace facefind {

namespace {
struct Blob {
	int x0, y0, x1, y1, area;
};

// 3×3 erosion then dilation (opening), then the reverse (closing).
std::vector<uint8_t> morph(const std::vector<uint8_t> &m, int w, int h, bool dilate)
{
	std::vector<uint8_t> out(m.size(), 0);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			bool v = !dilate;
			for (int dy = -1; dy <= 1; ++dy)
				for (int dx = -1; dx <= 1; ++dx) {
					const int xx = x + dx, yy = y + dy;
					const bool p = xx >= 0 && yy >= 0 && xx < w && yy < h && m[yy * w + xx];
					v = dilate ? (v || p) : (v && p);
				}
			out[y * w + x] = v;
		}
	return out;
}
}

QVector<QRectF> faces(const QImage &picture, int maxFaces)
{
	if (picture.isNull())
		return {};
	const int W = 240;
	const int H = std::max(1, int(std::lround(240.0 * picture.height() / picture.width())));
	const QImage img = picture.convertToFormat(QImage::Format_RGB32).scaled(W, H, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	std::vector<float> Y(W * H), Cb(W * H), Cr(W * H);
	std::vector<uint8_t> skin(W * H);
	for (int y = 0; y < H; ++y) {
		const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
		for (int x = 0; x < W; ++x) {
			const float r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
			const int i = y * W + x;
			Y[i] = 0.299f * r + 0.587f * g + 0.114f * b;
			Cb[i] = 128 - 0.168736f * r - 0.331264f * g + 0.5f * b;
			Cr[i] = 128 + 0.5f * r - 0.418688f * g - 0.081312f * b;
			skin[i] = Cr[i] >= 136 && Cr[i] <= 175 && Cb[i] >= 80 && Cb[i] <= 128 && Y[i] > 35 && Y[i] < 235 && r > g;
		}
	}
	skin = morph(morph(skin, W, H, false), W, H, true);  // opening
	skin = morph(morph(skin, W, H, true), W, H, false);  // closing

	// Connected regions (4-neighbours).
	std::vector<int> label(W * H, -1);
	std::vector<Blob> blobs;
	std::vector<int> stack;
	for (int i = 0; i < W * H; ++i) {
		if (!skin[i] || label[i] >= 0)
			continue;
		Blob b{W, H, 0, 0, 0};
		const int id = int(blobs.size());
		stack.push_back(i);
		label[i] = id;
		while (!stack.empty()) {
			const int p = stack.back();
			stack.pop_back();
			const int x = p % W, y = p / W;
			b.x0 = std::min(b.x0, x);
			b.y0 = std::min(b.y0, y);
			b.x1 = std::max(b.x1, x + 1);
			b.y1 = std::max(b.y1, y + 1);
			++b.area;
			const int nb[4] = {x > 0 ? p - 1 : -1, x < W - 1 ? p + 1 : -1, y > 0 ? p - W : -1, y < H - 1 ? p + W : -1};
			for (int q : nb)
				if (q >= 0 && skin[q] && label[q] < 0) {
					label[q] = id;
					stack.push_back(q);
				}
		}
		blobs.push_back(b);
	}

	struct Cand {
		QRectF box;
		double cx, cy, w, area;
	};
	std::vector<Cand> cands;
	const double N = double(W) * H;
	for (const Blob &b : blobs) {
		const int bw = b.x1 - b.x0, bh = b.y1 - b.y0;
		if (b.area < 0.0015 * N || b.area > 0.06 * N || bw < 3)
			continue;
		const double asp = double(bh) / bw, fill = double(b.area) / (bw * bh);
		if (asp < 0.7 || asp > 2.8 || fill < 0.4)
			continue;
		// The face part of the region: a head is about 1.35 times as tall as wide (the neck goes below).
		const int fh = std::min(bh, int(std::lround(1.35 * bw)));
		const int y0 = b.y0, y1 = std::min(H, b.y0 + fh);
		double sum = 0, sum2 = 0, gy = 0;
		int n = 0, cells = 0;
		std::vector<float> lum;
		for (int y = y0; y < y1; ++y)
			for (int x = b.x0; x < b.x1; ++x) {
				const int i = y * W + x;
				++cells;
				if (y + 1 < y1)
					gy += std::abs(Y[i + W] - Y[i]);
				if (skin[i]) {
					sum += Y[i];
					sum2 += Y[i] * Y[i];
					++n;
					lum.push_back(Y[i]);
				}
			}
		if (n < 8)
			continue;
		const double mean = sum / n, sd = std::sqrt(std::max(0.0, sum2 / n - mean * mean));
		std::nth_element(lum.begin(), lum.begin() + lum.size() / 2, lum.end());
		const double median = lum[lum.size() / 2];
		int dark = 0;
		for (int y = y0; y < y1; ++y)
			for (int x = b.x0; x < b.x1; ++x)
				if (Y[y * W + x] < 0.6 * median)
					++dark;
		const double darkRatio = double(dark) / cells;
		gy /= std::max(1, (y1 - y0 - 1) * bw);
		// Eyes, brows, mouth and hair: some dark, a lively skin, horizontal features.
		if (darkRatio < 0.08 || darkRatio > 0.45 || sd < 20 || gy < 10)
			continue;
		const double cx = (b.x0 + bw / 2.0) / W, cy = (y0 + 0.45 * fh) / H;
		cands.push_back({QRectF(double(b.x0) / W, double(y0) / H, double(bw) / W, double(fh) / H), cx, cy, double(bw) / W,
				 double(b.area)});
	}
	// A hand or a neck right under a face is not a face.
	QVector<QRectF> out;
	for (const Cand &c : cands) {
		bool under = false;
		for (const Cand &o : cands)
			if (&o != &c && std::abs(o.cx - c.cx) < std::max(o.w, c.w) && o.cy < c.cy && o.area > 0.4 * c.area)
				under = true;
		if (!under)
			out << c.box;
	}
	std::sort(out.begin(), out.end(), [](const QRectF &a, const QRectF &b) { return a.width() * a.height() > b.width() * b.height(); });
	if (out.size() > maxFaces)
		out.resize(maxFaces);
	std::sort(out.begin(), out.end(), [](const QRectF &a, const QRectF &b) { return a.center().x() < b.center().x(); });
	return out;
}

}
