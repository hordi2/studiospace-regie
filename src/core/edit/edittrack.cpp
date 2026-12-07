#include "edittrack.h"
#include "editrender.h"
#include <algorithm>
#include <climits>
#include <cmath>

namespace edit {

static QImage grey(const QImage &img)
{
	return img.convertToFormat(QImage::Format_Grayscale8);
}

QPoint findPatch(const QImage &frame, const QImage &patch, QPoint guess, int radius)
{
	const int pw = patch.width(), ph = patch.height();
	QPoint best = guess;
	qint64 bestSad = LLONG_MAX;
	// Coarse (every 2 px) then fine around the best.
	for (int pass = 0; pass < 2; ++pass) {
		const int step = pass == 0 ? 2 : 1;
		const int r = pass == 0 ? radius : 2;
		const QPoint centre = pass == 0 ? guess : best;
		for (int dy = -r; dy <= r; dy += step)
			for (int dx = -r; dx <= r; dx += step) {
				const int x0 = centre.x() + dx, y0 = centre.y() + dy;
				if (x0 < 0 || y0 < 0 || x0 + pw > frame.width() || y0 + ph > frame.height())
					continue;
				qint64 sad = 0;
				for (int y = 0; y < ph && sad < bestSad; y += 2) {
					const uchar *a = frame.constScanLine(y0 + y) + x0;
					const uchar *b = patch.constScanLine(y);
					for (int x = 0; x < pw; x += 2)
						sad += std::abs(int(a[x]) - int(b[x]));
				}
				// A little preference for small moves (steadier on flat areas).
				sad += qint64(std::abs(dx) + std::abs(dy)) * pw / 8;
				if (sad < bestSad) {
					bestSad = sad;
					best = QPoint(x0, y0);
				}
			}
	}
	return best;
}

QVector<Window::TrackPoint> trackWindow(const Project &p, const Clip &c, qint64 fromLocal, int dir,
					const std::function<bool(double)> &progress)
{
	QVector<Window::TrackPoint> out;
	if (!c.window.active() || (c.kind != "media" && c.kind != "sequence"))
		return c.window.track;
	Renderer r;
	const Media *m = p.mediaById(c.mediaId);
	const int W = 384;
	const int H = m && m->width > 0 ? std::max(64, int(std::lround(W * double(m->height) / m->width))) : 216;
	Clip raw = c;
	raw.grade = Grade();
	raw.window = Window();
	raw.qualifier = Qualifier();
	raw.effects.clear();
	const qint64 len = c.length();
	const qint64 step = 66; // ~15 points a second
	Window w = c.window.at(fromLocal);
	// Patch: the middle of the shape, 24..72 px.
	const int pw = std::clamp(int(w.w * W * 0.5), 24, 72), ph = std::clamp(int(w.h * H * 0.5), 24, 72);
	QImage f0 = grey(r.clipFrame(p, raw, c.start + fromLocal, W, H, false));
	if (f0.isNull())
		return c.window.track;
	QPoint pos(int(w.cx * W) - pw / 2, int(w.cy * H) - ph / 2);
	pos.setX(std::clamp(pos.x(), 0, W - pw));
	pos.setY(std::clamp(pos.y(), 0, H - ph));
	QImage patch = f0.copy(QRect(pos, QSize(pw, ph)));
	const QPointF offset(w.cx * W - (pos.x() + pw / 2.0), w.cy * H - (pos.y() + ph / 2.0));
	out.push_back({fromLocal, w.cx, w.cy});
	const qint64 total = dir > 0 ? len - fromLocal : fromLocal;
	for (qint64 t = fromLocal + dir * step; dir > 0 ? t < len : t >= 0; t += dir * step) {
		const QImage f = grey(r.clipFrame(p, raw, c.start + t, W, H, false));
		if (f.isNull())
			break;
		pos = findPatch(f, patch, pos, 18);
		// The patch slowly takes the new look (light, turning heads) without drifting.
		const QImage now = f.copy(QRect(pos, QSize(pw, ph)));
		for (int y = 0; y < ph; ++y) {
			uchar *a = patch.scanLine(y);
			const uchar *b = now.constScanLine(y);
			for (int x = 0; x < pw; ++x)
				a[x] = uchar((a[x] * 3 + b[x]) / 4);
		}
		const double cx = (pos.x() + pw / 2.0 + offset.x()) / W, cy = (pos.y() + ph / 2.0 + offset.y()) / H;
		out.push_back({t, std::clamp(cx, 0.0, 1.0), std::clamp(cy, 0.0, 1.0)});
		if (progress && !progress(double(std::abs(t - fromLocal)) / std::max<qint64>(1, total)))
			break;
	}
	// Merge: keep what was tracked on the other side.
	QVector<Window::TrackPoint> merged;
	for (const Window::TrackPoint &tp : c.window.track)
		if (dir > 0 ? tp.t < fromLocal : tp.t > fromLocal)
			merged.push_back(tp);
	merged += out;
	std::sort(merged.begin(), merged.end(), [](const auto &a, const auto &b) { return a.t < b.t; });
	return merged;
}

void matchShot(const QImage &shot, const QImage &reference, double gain[3], double lift[3])
{
	const Renderer::Stats a = Renderer::stats(shot), b = Renderer::stats(reference);
	for (int c = 0; c < 3; ++c) {
		// Same spread and mean, kept within sensible bounds.
		gain[c] = std::clamp(a.sd[c] > 0.01 ? b.sd[c] / a.sd[c] : 1.0, 0.6, 1.6);
		lift[c] = std::clamp(b.mean[c] - a.mean[c] * gain[c], -0.25, 0.25);
	}
}

} // namespace edit
