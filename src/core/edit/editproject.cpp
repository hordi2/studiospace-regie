#include "editproject.h"
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

extern "C" {
#include <libavformat/avformat.h>
}

namespace edit {

QString Media::name() const
{
	return QFileInfo(path).fileName();
}

bool Transform::operator==(const Transform &o) const
{
	return x == o.x && y == o.y && scale == o.scale && rotation == o.rotation && opacity == o.opacity;
}

bool Grade::hasCurves() const
{
	for (const QVector<QPointF> &c : curves)
		for (const QPointF &pt : c)
			if (std::abs(pt.x() - pt.y()) > 1e-4)
				return true;
	return false;
}

double curveAt(const QVector<QPointF> &in, double x)
{
	x = std::clamp(x, 0.0, 1.0);
	if (in.isEmpty())
		return x;
	QVector<QPointF> p = in;
	if (p.first().x() > 0.001)
		p.prepend(QPointF(0, 0));
	if (p.last().x() < 0.999)
		p.append(QPointF(1, 1));
	const int n = p.size();
	if (x <= p[0].x())
		return std::clamp(p[0].y(), 0.0, 1.0);
	if (x >= p[n - 1].x())
		return std::clamp(p[n - 1].y(), 0.0, 1.0);
	// Monotone cubic (Fritsch-Carlson): smooth, never overshoots between points.
	QVector<double> d(n - 1), m(n);
	for (int i = 0; i + 1 < n; ++i)
		d[i] = (p[i + 1].y() - p[i].y()) / std::max(1e-6, p[i + 1].x() - p[i].x());
	m[0] = d[0];
	m[n - 1] = d[n - 2];
	for (int i = 1; i + 1 < n; ++i)
		m[i] = d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2;
	for (int i = 0; i + 1 < n; ++i) {
		if (std::abs(d[i]) < 1e-9) {
			m[i] = m[i + 1] = 0;
			continue;
		}
		const double a = m[i] / d[i], b = m[i + 1] / d[i], h = a * a + b * b;
		if (h > 9) {
			const double t = 3 / std::sqrt(h);
			m[i] = t * a * d[i];
			m[i + 1] = t * b * d[i];
		}
	}
	int i = 0;
	while (i + 2 < n && x > p[i + 1].x())
		++i;
	const double hx = p[i + 1].x() - p[i].x(), t = (x - p[i].x()) / std::max(1e-6, hx);
	const double t2 = t * t, t3 = t2 * t;
	const double y = (2 * t3 - 3 * t2 + 1) * p[i].y() + (t3 - 2 * t2 + t) * hx * m[i] + (-2 * t3 + 3 * t2) * p[i + 1].y()
			 + (t3 - t2) * hx * m[i + 1];
	return std::clamp(y, 0.0, 1.0);
}

Window Window::at(double local) const
{
	if (track.isEmpty())
		return *this;
	Window w = *this;
	if (local <= track.first().t) {
		w.cx = track.first().cx, w.cy = track.first().cy;
	} else if (local >= track.last().t) {
		w.cx = track.last().cx, w.cy = track.last().cy;
	} else {
		for (int i = 0; i + 1 < track.size(); ++i)
			if (local < track[i + 1].t) {
				const double k = (local - track[i].t) / std::max<double>(1, track[i + 1].t - track[i].t);
				w.cx = track[i].cx + (track[i + 1].cx - track[i].cx) * k;
				w.cy = track[i].cy + (track[i + 1].cy - track[i].cy) * k;
				break;
			}
	}
	return w;
}

double Qualifier::maskAt(double h, double s, double l) const
{
	auto soft = [this](double v, double lo, double hi) {
		const double f = 0.02 + softness * 0.2;
		if (v < lo - f || v > hi + f)
			return 0.0;
		if (v < lo)
			return (v - (lo - f)) / f;
		if (v > hi)
			return ((hi + f) - v) / f;
		return 1.0;
	};
	const double dh = std::abs(std::fmod(h - hue + 540.0, 360.0) - 180.0); // 0..180
	const double fh = 4 + softness * 40;
	const double mh = dh <= hueWidth ? 1.0 : dh >= hueWidth + fh ? 0.0 : 1 - (dh - hueWidth) / fh;
	double m = mh * soft(s, satMin, satMax) * soft(l, lumMin, lumMax);
	m = m * m * (3 - 2 * m);
	return invert ? 1 - m : m;
}

double ChromaKey::alphaAt(double cb, double cr, double kcb, double kcr) const
{
	// Compared with the key colour in the colour plane: how far off its
	// direction (perp) and how much weaker (along < 1). A darker part of the
	// screen (vignette, shadow) has the same direction with less colour, so
	// weakness counts less than a change of direction.
	const double kl = std::max(1e-6, std::hypot(kcb, kcr));
	const double along = (cb * kcb + cr * kcr) / (kl * kl);
	if (along <= 0)
		return 1;
	const double perp = std::abs(cb * kcr - cr * kcb) / (kl * kl);
	const double d = std::hypot(perp, std::max(0.0, 1 - along) * 0.6);
	const double lo = tolerance * 1.2, hi = lo + 0.05 + softness * 0.8;
	if (d <= lo)
		return 0;
	if (d >= hi)
		return 1;
	const double t = (d - lo) / (hi - lo);
	return t * t * (3 - 2 * t);
}

Stabilize::Point Stabilize::at(double local) const
{
	if (path.isEmpty())
		return {};
	if (local <= path.first().t)
		return path.first();
	if (local >= path.last().t)
		return path.last();
	for (int i = 0; i + 1 < path.size(); ++i)
		if (local < path[i + 1].t) {
			const double k = (local - path[i].t) / std::max<double>(1, path[i + 1].t - path[i].t);
			Point p;
			p.t = qint64(local);
			p.dx = path[i].dx + (path[i + 1].dx - path[i].dx) * k;
			p.dy = path[i].dy + (path[i + 1].dy - path[i].dy) * k;
			p.rot = path[i].rot + (path[i + 1].rot - path[i].rot) * k;
			return p;
		}
	return path.last();
}

QVector<Stabilize::Point> stabilizePath(const QVector<Stabilize::Point> &motion, double smooth)
{
	const int n = motion.size();
	QVector<Stabilize::Point> out(n);
	if (n == 0)
		return out;
	// Where the camera went (sum of the steps) ...
	QVector<double> px(n), py(n), pr(n);
	for (int i = 0; i < n; ++i) {
		px[i] = (i ? px[i - 1] : 0) + motion[i].dx;
		py[i] = (i ? py[i - 1] : 0) + motion[i].dy;
		pr[i] = (i ? pr[i - 1] : 0) + motion[i].rot;
	}
	// ... and where it should have gone: a gaussian average over up to ~2 s.
	const int radius = std::max(1, int(std::lround(2 + smooth * 28)));
	const double sigma = radius / 2.0;
	for (int i = 0; i < n; ++i) {
		double sx = 0, sy = 0, sr = 0, w = 0;
		for (int k = -radius; k <= radius; ++k) {
			const int j = std::clamp(i + k, 0, n - 1);
			const double g = std::exp(-(k * k) / (2 * sigma * sigma));
			sx += px[j] * g, sy += py[j] * g, sr += pr[j] * g, w += g;
		}
		out[i].t = motion[i].t;
		out[i].dx = sx / w - px[i];
		out[i].dy = sy / w - py[i];
		out[i].rot = sr / w - pr[i];
	}
	return out;
}

bool Grade::isNeutral() const
{
	if (!look.isEmpty() && lookAmount > 0)
		return false;
	if (hasCurves())
		return false;
	for (int c = 0; c < 3; ++c)
		if (std::abs(matchGain[c] - 1) > 1e-4 || std::abs(matchLift[c]) > 1e-4)
			return false;
	if (exposure || contrast || saturation || temperature || tint)
		return false;
	for (int c = 0; c < 3; ++c)
		if (lift[c] || gamma[c] || gain[c])
			return false;
	return true;
}

QString Grade::key() const
{
	QString k = look + QString(":%1").arg(lookAmount, 0, 'f', 3);
	for (double v : {exposure, contrast, saturation, temperature, tint})
		k += QString(":%1").arg(v, 0, 'f', 3);
	for (int c = 0; c < 3; ++c)
		k += QString(":%1:%2:%3").arg(lift[c], 0, 'f', 3).arg(gamma[c], 0, 'f', 3).arg(gain[c], 0, 'f', 3);
	for (int c = 0; c < 3; ++c)
		k += QString(":m%1:%2").arg(matchGain[c], 0, 'f', 4).arg(matchLift[c], 0, 'f', 4);
	for (int c = 0; c < 4; ++c) {
		k += "|";
		for (const QPointF &pt : curves[c])
			k += QString("%1,%2;").arg(pt.x(), 0, 'f', 3).arg(pt.y(), 0, 'f', 3);
	}
	return k;
}

QVector<Named> easeIds()
{
	return {{"lineaire", "Linéaire"}, {"doux", "Doux (entrée et sortie)"}, {"entree", "Accélère"},
		{"sortie", "Ralentit"}, {"rebond", "Rebond"}};
}

double ease(const QString &id, double t)
{
	t = std::clamp(t, 0.0, 1.0);
	if (id == "lineaire")
		return t;
	if (id == "entree")
		return t * t * t;
	if (id == "sortie")
		return 1 - std::pow(1 - t, 3);
	if (id == "rebond") {
		// Goes a little past, then settles (easeOutBack).
		const double c1 = 1.70158, c3 = c1 + 1;
		return 1 + c3 * std::pow(t - 1, 3) + c1 * std::pow(t - 1, 2);
	}
	return t < 0.5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
}

static Transform mixXf(const Transform &a, const Transform &b, double k)
{
	Transform t;
	t.x = a.x + (b.x - a.x) * k;
	t.y = a.y + (b.y - a.y) * k;
	t.scale = a.scale + (b.scale - a.scale) * k;
	t.rotation = a.rotation + (b.rotation - a.rotation) * k;
	t.opacity = std::clamp(a.opacity + (b.opacity - a.opacity) * k, 0.0, 1.0);
	return t;
}

Transform Clip::transformAt(double local) const
{
	if (!keys.isEmpty()) {
		if (local <= keys.first().t)
			return keys.first().xf;
		for (int i = 0; i + 1 < keys.size(); ++i)
			if (local < keys[i + 1].t) {
				const double span = std::max<qint64>(1, keys[i + 1].t - keys[i].t);
				return mixXf(keys[i].xf, keys[i + 1].xf, ease(keys[i].ease, (local - keys[i].t) / span));
			}
		return keys.last().xf;
	}
	if (animated)
		return mixXf(xf, xfEnd, ease("doux", local / std::max<double>(1, length())));
	return xf;
}

double Clip::volumeAt(double local) const
{
	// Only the keys that set the sound count.
	int prev = -1, next = -1;
	for (int i = 0; i < keys.size(); ++i) {
		if (keys[i].volume < 0)
			continue;
		if (keys[i].t <= local)
			prev = i;
		else if (next < 0)
			next = i;
	}
	if (prev < 0 && next < 0)
		return volume;
	if (prev < 0)
		return keys[next].volume;
	if (next < 0)
		return keys[prev].volume;
	const double span = std::max<qint64>(1, keys[next].t - keys[prev].t);
	return keys[prev].volume + (keys[next].volume - keys[prev].volume) * ease(keys[prev].ease, (local - keys[prev].t) / span);
}

int Clip::keyAt(qint64 t, qint64 tolerance) const
{
	for (int i = 0; i < keys.size(); ++i)
		if (std::abs(keys[i].t - t) <= tolerance)
			return i;
	return -1;
}

int Clip::setKey(const Keyframe &k)
{
	int i = keyAt(k.t);
	if (i >= 0) {
		const double vol = keys[i].volume;
		keys[i] = k;
		if (k.volume < 0)
			keys[i].volume = vol; // a picture key keeps the sound level set there
	} else {
		keys.push_back(k);
		std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.t < b.t; });
		i = keyAt(k.t);
	}
	return i;
}

qint64 Clip::length() const
{
	return std::max<qint64>(1, qint64(std::llround(sourceLength() / std::max(0.01, speed))));
}

double Clip::sourceAt(double t) const
{
	const double local = std::clamp(t - start, 0.0, double(length()));
	const double s = local * speed;
	return reverse ? double(out) - s : double(in) + s;
}

qint64 Project::duration() const
{
	qint64 d = 0;
	for (const Clip &c : clips)
		d = std::max(d, c.end());
	return d;
}

const Media *Project::mediaById(const QString &id) const
{
	for (const Media &m : media)
		if (m.id == id)
			return &m;
	return nullptr;
}

Clip *Project::clipById(const QString &id)
{
	for (Clip &c : clips)
		if (c.id == id)
			return &c;
	return nullptr;
}

const Clip *Project::clipById(const QString &id) const
{
	for (const Clip &c : clips)
		if (c.id == id)
			return &c;
	return nullptr;
}

QVector<int> Project::clipsOnTrack(int track) const
{
	QVector<int> v;
	for (int i = 0; i < clips.size(); ++i)
		if (clips[i].track == track)
			v.push_back(i);
	std::sort(v.begin(), v.end(), [&](int a, int b) { return clips[a].start < clips[b].start; });
	return v;
}

int Project::previousOnTrack(int index) const
{
	const Clip &c = clips[index];
	int best = -1;
	for (int i = 0; i < clips.size(); ++i) {
		if (i == index || clips[i].track != c.track)
			continue;
		if (std::llabs(clips[i].end() - c.start) <= 2 && (best < 0 || clips[i].start > clips[best].start))
			best = i;
	}
	return best;
}

int Project::nextOnTrack(int index) const
{
	const Clip &c = clips[index];
	for (int i = 0; i < clips.size(); ++i)
		if (i != index && clips[i].track == c.track && std::llabs(clips[i].start - c.end()) <= 2)
			return i;
	return -1;
}

QString Project::newId(const QString &prefix) const
{
	auto elsewhere = [this](const QString &id) {
		for (const Timeline &t : timelines) {
			if (t.id == id)
				return true;
			for (const Clip &c : t.clips)
				if (c.id == id)
					return true;
		}
		return id == timelineId;
	};
	for (int n = clips.size() + media.size() + 1;; ++n) {
		const QString id = prefix + QString::number(n);
		if (!mediaById(id) && !clipById(id) && !elsewhere(id))
			return id;
	}
}

bool probe(const QString &path, Media &m, QString *error)
{
	m.path = path;
	const QString suffix = QFileInfo(path).suffix().toLower();
	static const QStringList images = {"png", "jpg", "jpeg", "webp", "bmp", "gif", "tif", "tiff", "heic", "svg"};
	if (images.contains(suffix)) {
		QImageReader r(path);
		const QSize s = r.size();
		if (!s.isValid() && !r.canRead()) {
			if (error)
				*error = r.errorString();
			return false;
		}
		m.kind = Media::Image;
		m.width = s.width();
		m.height = s.height();
		m.durationMs = 0;
		return true;
	}
	AVFormatContext *fmt = nullptr;
	if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) < 0) {
		if (error)
			*error = QStringLiteral("unreadable");
		return false;
	}
	avformat_find_stream_info(fmt, nullptr);
	m.durationMs = fmt->duration > 0 ? fmt->duration / 1000 : 0;
	bool video = false;
	for (unsigned i = 0; i < fmt->nb_streams; ++i) {
		AVStream *st = fmt->streams[i];
		if (st->disposition & AV_DISPOSITION_ATTACHED_PIC)
			continue;
		if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !video) {
			video = true;
			m.width = st->codecpar->width;
			m.height = st->codecpar->height;
			const AVRational r = st->avg_frame_rate.num ? st->avg_frame_rate : st->r_frame_rate;
			m.fps = r.den ? double(r.num) / r.den : 30;
			if (st->duration > 0 && m.durationMs <= 0)
				m.durationMs = st->duration * 1000 * st->time_base.num / st->time_base.den;
		} else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
			m.hasAudio = true;
		}
	}
	if (m.durationMs <= 0 && (video || m.hasAudio)) {
		// A file still being written (a live recording): no duration in it
		// yet. The last packets near the end of the file tell how long it is.
		const int64_t size = fmt->pb ? avio_size(fmt->pb) : 0;
		const int64_t t0 = fmt->start_time != AV_NOPTS_VALUE ? fmt->start_time : 0;
		if (size > 0 && av_seek_frame(fmt, -1, std::max<int64_t>(0, size - 3 * 1024 * 1024), AVSEEK_FLAG_BYTE) >= 0) {
			AVPacket *pkt = av_packet_alloc();
			int64_t last = 0;
			for (int n = 0; n < 20000 && av_read_frame(fmt, pkt) >= 0; ++n) {
				const AVStream *st = fmt->streams[pkt->stream_index];
				const int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
				if (ts != AV_NOPTS_VALUE)
					last = std::max(last, av_rescale_q(ts, st->time_base, AVRational{1, AV_TIME_BASE}) - t0);
				av_packet_unref(pkt);
			}
			av_packet_free(&pkt);
			m.durationMs = last / 1000;
		}
	}
	avformat_close_input(&fmt);
	if (!video && !m.hasAudio) {
		if (error)
			*error = QStringLiteral("no picture or sound");
		return false;
	}
	m.kind = video ? Media::Video : Media::Audio;
	return m.durationMs > 0;
}

QString Project::importMedia(const QString &path, QString *error)
{
	for (const Media &m : media)
		if (m.path == path)
			return m.id;
	Media m;
	if (!probe(path, m, error))
		return {};
	m.id = newId("m");
	media.push_back(m);
	return m.id;
}

QString Project::addToTimeline(const QString &mediaId, int track, qint64 start)
{
	const Media *m = mediaById(mediaId);
	if (!m)
		return {};
	if (m->kind == Media::Audio && !isAudioTrack(track))
		track = kA1;
	if (m->kind != Media::Audio && !isVideoTrack(track))
		track = 0;
	if (start < 0) {
		start = 0;
		for (const Clip &c : clips)
			if (c.track == track)
				start = std::max(start, c.end());
	}
	Clip c;
	c.id = newId("c");
	c.mediaId = mediaId;
	c.track = track;
	c.start = start;
	c.in = 0;
	c.out = m->kind == Media::Image ? 5000 : m->durationMs;
	clips.push_back(c);
	if (m->kind == Media::Video && m->hasAudio) {
		Clip a = c;
		a.id = newId("c");
		a.track = kA1 + std::min(track, kMaxTracks - 1);
		a.link = c.id;
		clips.back().link = c.id;
		clips.push_back(a);
	}
	return c.id;
}

// The clip and the clips linked to it.
static QVector<int> withLinked(const Project &p, const QString &clipId)
{
	QVector<int> out;
	const Clip *c = p.clipById(clipId);
	if (!c)
		return out;
	for (int i = 0; i < p.clips.size(); ++i)
		if (p.clips[i].id == clipId || (!c->link.isEmpty() && p.clips[i].link == c->link))
			out << i;
	return out;
}

static qint64 mediaLen(const Project &p, const Clip &c)
{
	if (c.kind == "sequence")
		return std::max<qint64>(1, p.timelineDuration(c.sequence));
	const Media *m = p.mediaById(c.mediaId);
	return c.kind == "media" && m && m->kind != Media::Image ? m->durationMs : (1LL << 40);
}

// Moves the head edge of clip i to timeline `at` (in/start change), within the media.
static bool setHead(Project &p, int i, qint64 at)
{
	Clip &o = p.clips[i];
	if (o.reverse)
		return false;
	const qint64 minAt = o.start - qint64(o.in / std::max(0.01, o.speed));
	at = std::clamp(at, minAt, o.end() - 100);
	if (at == o.start)
		return false;
	o.in += qint64((at - o.start) * o.speed);
	o.in = std::max<qint64>(0, o.in);
	for (Keyframe &k : o.keys) // key frames, tracking, stabilisation stay on the same pictures
		k.t -= at - o.start;
	for (Window::TrackPoint &tp : o.window.track)
		tp.t -= at - o.start;
	for (Stabilize::Point &sp : o.stab.path)
		sp.t -= at - o.start;
	for (Stabilize::Point &sp : o.stab.motion)
		sp.t -= at - o.start;
	o.start = at;
	return true;
}

static bool setTail(Project &p, int i, qint64 at)
{
	Clip &o = p.clips[i];
	if (o.reverse)
		return false;
	const qint64 maxAt = o.start + qint64((mediaLen(p, o) - o.in) / std::max(0.01, o.speed));
	at = std::clamp(at, o.start + 100, maxAt);
	if (at == o.end())
		return false;
	o.out = std::min(mediaLen(p, o), o.in + qint64((at - o.start) * o.speed));
	return true;
}

bool Project::roll(const QString &clipId, qint64 cutAt)
{
	const Clip *c = clipById(clipId);
	if (!c)
		return false;
	const int ci = int(c - clips.data());
	const int pi = previousOnTrack(ci);
	if (pi < 0)
		return false;
	// Limits: both clips keep 100 ms and stay inside their media.
	const Clip &a = clips[pi], &b = clips[ci];
	const qint64 lo = std::max(a.start + 100, b.start - qint64(b.in / std::max(0.01, b.speed)));
	const qint64 hi = std::min(b.end() - 100, a.start + qint64((mediaLen(*this, a) - a.in) / std::max(0.01, a.speed)));
	if (lo > hi || a.reverse || b.reverse)
		return false;
	cutAt = std::clamp(cutAt, lo, hi);
	const QVector<int> la = withLinked(*this, a.id), lb = withLinked(*this, b.id);
	const qint64 dA = cutAt - a.end(), dB = cutAt - b.start;
	bool moved = false;
	for (int i : la)
		moved |= setTail(*this, i, clips[i].end() + dA);
	for (int i : lb)
		moved |= setHead(*this, i, clips[i].start + dB);
	return moved;
}

bool Project::ripple(const QString &clipId, bool head, qint64 edgeAt)
{
	const Clip *c = clipById(clipId);
	if (!c)
		return false;
	const int ci = int(c - clips.data());
	const QVector<int> group = withLinked(*this, clipId);
	const qint64 oldEnd = clips[ci].end();
	const qint64 oldLen = clips[ci].length();
	qint64 delta = 0; // change of length
	if (head) {
		// Trimming the head: the clip stays where it starts, its content shifts.
		const qint64 start = clips[ci].start;
		const qint64 d = edgeAt - start; // > 0 cuts, < 0 extends
		for (int i : group) {
			const qint64 s0 = clips[i].start;
			if (setHead(*this, i, clips[i].start + d))
				clips[i].start = s0;
		}
		delta = clips[ci].length() - oldLen;
	} else {
		const qint64 d = edgeAt - oldEnd;
		for (int i : group)
			setTail(*this, i, clips[i].end() + d);
		delta = clips[ci].length() - oldLen;
	}
	if (delta == 0)
		return false;
	for (int i = 0; i < clips.size(); ++i)
		if (!group.contains(i) && clips[i].start >= oldEnd - 1)
			clips[i].start = std::max<qint64>(0, clips[i].start + delta);
	return true;
}

bool Project::slip(const QString &clipId, qint64 sourceDelta)
{
	bool moved = false;
	for (int i : withLinked(*this, clipId)) {
		Clip &o = clips[i];
		if (o.kind != "media" && o.kind != "sequence")
			continue;
		const qint64 d = std::clamp(sourceDelta, -o.in, mediaLen(*this, o) - o.out);
		o.in += d;
		o.out += d;
		moved |= d != 0;
	}
	return moved;
}

bool Project::slide(const QString &clipId, qint64 delta)
{
	const Clip *c = clipById(clipId);
	if (!c || delta == 0)
		return false;
	const int ci = int(c - clips.data());
	const int pi = previousOnTrack(ci), ni = nextOnTrack(ci);
	// The neighbours give or take the room; limited by them.
	if (pi >= 0)
		delta = std::max(delta, clips[pi].start + 100 - clips[ci].start);
	if (ni >= 0)
		delta = std::min(delta, clips[ni].end() - 100 - clips[ci].end());
	if (pi < 0)
		delta = std::max(delta, -clips[ci].start);
	const qint64 newStart = clips[ci].start + delta;
	if (pi >= 0 && !setTail(*this, pi, newStart))
		return false;
	if (ni >= 0 && !setHead(*this, ni, newStart + clips[ci].length()))
		return false;
	for (int i : withLinked(*this, clipId))
		clips[i].start += delta;
	return true;
}

QString Project::placeEdit(const QString &mediaId, qint64 in, qint64 out, int track, qint64 at, bool insert)
{
	const Media *m = mediaById(mediaId);
	if (!m)
		return {};
	if (m->kind != Media::Image)
		out = std::min(out, m->durationMs);
	if (out - in < 40)
		return {};
	const qint64 len = out - in;
	const bool withSound = m->kind == Media::Video && m->hasAudio && isVideoTrack(track);
	const int soundTrack = kA1 + std::min(track, kMaxTracks - 1);
	// Cuts whatever crosses `t` (and its linked sound with it).
	auto cutAt = [&](qint64 t, int track) {
		for (int k = 0; k < clips.size(); ++k)
			if ((track < 0 || clips[k].track == track) && clips[k].start < t && clips[k].end() > t)
				split(clips[k].id, t);
	};
	if (insert) {
		// Everything at or after `at`, on every track, moves right.
		cutAt(at, -1);
		for (Clip &o : clips)
			if (o.start >= at)
				o.start += len;
	} else {
		for (int t : {track, withSound ? soundTrack : -2}) {
			if (t < -1)
				continue;
			cutAt(at, t);
			cutAt(at + len, t);
			for (int k = int(clips.size()) - 1; k >= 0; --k)
				if (clips[k].track == t && clips[k].start >= at && clips[k].end() <= at + len)
					clips.remove(k);
		}
	}
	Clip c;
	c.id = newId("c");
	c.mediaId = mediaId;
	c.track = m->kind == Media::Audio && !isAudioTrack(track) ? int(kA1) : track;
	c.start = at;
	c.in = in;
	c.out = out;
	clips.push_back(c);
	if (withSound) {
		Clip a = c;
		a.id = newId("c");
		a.track = soundTrack;
		a.link = c.id;
		clips.back().link = c.id;
		clips.push_back(a);
	}
	return c.id;
}

qint64 Project::snapPoint(qint64 ms, qint64 range, const QString &ignoreLink) const
{
	qint64 best = ms, bestD = range + 1;
	auto consider = [&](qint64 t) {
		const qint64 d = std::abs(t - ms);
		if (d < bestD) {
			bestD = d;
			best = t;
		}
	};
	consider(0);
	for (const Clip &c : clips) {
		if (!ignoreLink.isEmpty() && (c.id == ignoreLink || c.link == ignoreLink))
			continue;
		consider(c.start);
		consider(c.end());
	}
	for (const Repere &r : reperes)
		consider(r.ms);
	return bestD <= range ? best : ms;
}

bool Project::switchAngle(const QString &clipId, const QString &mediaId)
{
	Clip *c = clipById(clipId);
	const Media *to = mediaById(mediaId);
	if (!c || !to || !c->multicam || c->mediaId == mediaId)
		return false;
	const Media *from = mediaById(c->mediaId);
	if (!from)
		return false;
	// Same moment of the live: programme time = media time + syncMs.
	const qint64 shift = from->syncMs - to->syncMs;
	const qint64 in = c->in + shift, out = c->out + shift;
	if (in < 0 || (to->durationMs > 0 && out > to->durationMs + 40))
		return false;
	c->mediaId = mediaId;
	c->in = in;
	c->out = to->durationMs > 0 ? std::min(out, to->durationMs) : out;
	c->xf = Transform();
	c->xfEnd = Transform();
	c->animated = false;
	return true;
}

QString Project::multicamClipAt(qint64 at) const
{
	for (const Clip &c : clips)
		if (c.multicam && c.track == 0 && at >= c.start && at < c.end())
			return c.id;
	return {};
}

QString Project::cutToAngle(qint64 at, const QString &mediaId)
{
	QString id = multicamClipAt(at);
	if (id.isEmpty())
		return {};
	const Clip *c = clipById(id);
	if (c->mediaId == mediaId)
		return id;
	if (at > c->start + 10 && split(id, at)) {
		// The right part is the clip that now starts at `at`.
		id = multicamClipAt(at);
		if (Clip *r = clipById(id)) {
			r->transition.clear();
			r->transitionMs = 0;
		}
	}
	return switchAngle(id, mediaId) ? id : QString();
}

QString Project::angleName(const QString &mediaId) const
{
	if (mediaId == programMedia)
		return QStringLiteral("Programme");
	const int i = int(angles.indexOf(mediaId));
	const Media *m = mediaById(mediaId);
	QString n = m ? QFileInfo(m->path).completeBaseName() : QString();
	// "StudioSpace 2026-… ISO 2 Grace" → "Grace".
	const int k = int(n.indexOf(" ISO "));
	if (k >= 0) {
		n = n.mid(k + 5);
		const int sp = int(n.indexOf(' '));
		n = sp >= 0 ? n.mid(sp + 1) : n;
	}
	return i >= 0 ? QString("%1 · %2").arg(i + 1).arg(n) : n;
}

bool Project::split(const QString &clipId, qint64 at)
{
	Clip *c = clipById(clipId);
	if (!c || at <= c->start + 10 || at >= c->end() - 10)
		return false;
	auto cut = [&](Clip &orig, const QString &newLink) {
		Clip right = orig;
		right.id = newId("c");
		const double src = orig.sourceAt(at);
		const double f = double(at - orig.start) / std::max<qint64>(1, orig.length());
		if (orig.reverse) {
			right.out = qint64(src);
			orig.in = qint64(src);
		} else {
			right.in = qint64(src);
			orig.out = qint64(src);
		}
		right.start = at;
		right.transition.clear();
		right.transitionMs = 0;
		right.fadeIn = 0;
		orig.fadeOut = 0;
		right.animIn.clear();
		orig.animOut.clear();
		right.link = newLink;
		if (orig.animated) { // the move continues across the cut
			Transform mid;
			mid.x = orig.xf.x + (orig.xfEnd.x - orig.xf.x) * f;
			mid.y = orig.xf.y + (orig.xfEnd.y - orig.xf.y) * f;
			mid.scale = orig.xf.scale + (orig.xfEnd.scale - orig.xf.scale) * f;
			mid.rotation = orig.xf.rotation + (orig.xfEnd.rotation - orig.xf.rotation) * f;
			mid.opacity = orig.xf.opacity + (orig.xfEnd.opacity - orig.xf.opacity) * f;
			right.xf = mid;
			orig.xfEnd = mid;
		}
		for (Window::TrackPoint &tp : right.window.track)
			tp.t -= at - orig.start;
		for (Stabilize::Point &sp : right.stab.path)
			sp.t -= at - orig.start;
		for (Stabilize::Point &sp : right.stab.motion)
			sp.t -= at - orig.start;
		if (!orig.keys.isEmpty()) { // each side keeps its keys, with one at the cut
			const qint64 local = at - orig.start;
			Keyframe cutKey;
			cutKey.t = local;
			cutKey.xf = orig.transformAt(local);
			bool hasVol = false;
			for (const Keyframe &k : orig.keys)
				hasVol |= k.volume >= 0;
			cutKey.volume = hasVol ? orig.volumeAt(local) : -1;
			QVector<Keyframe> left, rightKeys;
			for (const Keyframe &k : orig.keys) {
				if (k.t < local) {
					left.push_back(k);
					cutKey.ease = k.ease;
				} else if (k.t > local) {
					Keyframe r = k;
					r.t -= local;
					rightKeys.push_back(r);
				}
			}
			left.push_back(cutKey);
			cutKey.t = 0;
			rightKeys.prepend(cutKey);
			orig.keys = left;
			right.keys = rightKeys;
		}
		clips.push_back(right);
		return right.id;
	};
	const QString link = c->link;
	const QString rightId = cut(*c, QString());
	if (!link.isEmpty()) {
		Clip *right = clipById(rightId);
		right->link = rightId;
		for (Clip &o : clips)
			if (o.id != clipId && o.id != rightId && o.link == link && o.start < at && o.end() > at) {
				Clip *left = &o;
				const QString id2 = cut(*left, rightId);
				Q_UNUSED(id2);
				break;
			}
	}
	return true;
}

void Project::remove(const QString &clipId, bool ripple)
{
	const Clip *c = clipById(clipId);
	if (!c)
		return;
	const QString link = c->link;
	const qint64 a = c->start, len = c->length();
	QVector<int> tracks;
	for (int i = clips.size() - 1; i >= 0; --i)
		if (clips[i].id == clipId || (!link.isEmpty() && clips[i].link == link)) {
			tracks.push_back(clips[i].track);
			clips.removeAt(i);
		}
	if (ripple)
		for (Clip &o : clips)
			if (tracks.contains(o.track) && o.start >= a)
				o.start -= len;
}

void Project::setSpeed(const QString &clipId, double speed)
{
	Clip *c = clipById(clipId);
	if (!c)
		return;
	speed = std::clamp(speed, 0.1, 8.0);
	const qint64 oldEnd = c->end();
	const QString link = c->link;
	for (Clip &o : clips)
		if (o.id == clipId || (!link.isEmpty() && o.link == link))
			o.speed = speed;
	// Clips after it on the same tracks follow (ripple), so nothing overlaps.
	const qint64 delta = c->end() - oldEnd;
	QVector<int> tracks;
	for (const Clip &o : clips)
		if (o.id == clipId || (!link.isEmpty() && o.link == link))
			tracks.push_back(o.track);
	for (Clip &o : clips)
		if (tracks.contains(o.track) && o.start >= oldEnd - 2 && o.id != clipId && (link.isEmpty() || o.link != link))
			o.start += delta;
}

QStringList Project::formats()
{
	return {"16:9", "9:16", "1:1", "4:5"};
}

void Project::setFormat(const QString &f, int shortSide)
{
	format = formats().contains(f) ? f : QStringLiteral("16:9");
	shortSide = std::clamp(shortSide, 360, 2160);
	auto even = [](double v) { return int(std::lround(v / 2)) * 2; };
	if (format == "16:9") {
		height = shortSide;
		width = even(shortSide * 16.0 / 9.0);
	} else if (format == "9:16") {
		width = shortSide;
		height = even(shortSide * 16.0 / 9.0);
	} else if (format == "1:1") {
		width = height = shortSide;
	} else { // 4:5
		width = shortSide;
		height = even(shortSide * 5.0 / 4.0);
	}
}

// --- JSON ----------------------------------------------------------------------------

namespace {
QJsonArray arr3(const double *v)
{
	return QJsonArray{v[0], v[1], v[2]};
}
void read3(const QJsonValue &j, double *v)
{
	const QJsonArray a = j.toArray();
	for (int i = 0; i < 3; ++i)
		v[i] = a.size() > i ? a[i].toDouble() : 0;
}
QJsonObject xfJson(const Transform &t)
{
	return {{"x", t.x}, {"y", t.y}, {"echelle", t.scale}, {"rotation", t.rotation}, {"opacite", t.opacity}};
}
QJsonArray keysJson(const QVector<Keyframe> &keys)
{
	QJsonArray a;
	for (const Keyframe &k : keys)
		a.append(QJsonObject{{"t", k.t}, {"transform", xfJson(k.xf)}, {"volume", k.volume}, {"courbe", k.ease}});
	return a;
}

Transform xfFrom(const QJsonObject &o)
{
	Transform t;
	t.x = o["x"].toDouble();
	t.y = o["y"].toDouble();
	t.scale = o["echelle"].toDouble(1);
	t.rotation = o["rotation"].toDouble();
	t.opacity = o["opacite"].toDouble(1);
	return t;
}
} // namespace

static QJsonObject fxJson(const AudioFx &f)
{
	return QJsonObject{{"graves", f.low}, {"mediums", f.mid}, {"aigus", f.high}, {"mediumsHz", f.midHz},
			   {"coupeBas", f.rumble}, {"debruitage", f.denoise}, {"compresseur", f.comp}};
}

static AudioFx fxFrom(const QJsonObject &j)
{
	AudioFx f;
	f.low = j["graves"].toDouble();
	f.mid = j["mediums"].toDouble();
	f.high = j["aigus"].toDouble();
	f.midHz = j["mediumsHz"].toDouble(2500);
	f.rumble = j["coupeBas"].toBool();
	f.denoise = j["debruitage"].toDouble();
	f.comp = j["compresseur"].toDouble();
	return f;
}

QString Project::trackRole(int track) const
{
	const QString r = mixer.value(track).role;
	if (!r.isEmpty())
		return r;
	return track == kA1 + 1 ? QStringLiteral("musique") : QStringLiteral("voix");
}

// Words as compact triples [a, b, "text"].
static QJsonArray wordsJson(const QVector<Word> &ws)
{
	QJsonArray a;
	for (const Word &w : ws)
		a.append(QJsonArray{w.a, w.b, w.text});
	return a;
}

static QVector<Word> wordsFrom(const QJsonArray &a)
{
	QVector<Word> ws;
	ws.reserve(a.size());
	for (const QJsonValue &v : a) {
		const QJsonArray t = v.toArray();
		if (t.size() >= 3)
			ws.push_back({t[0].toInteger(), t[1].toInteger(), t[2].toString()});
	}
	return ws;
}

static QJsonObject subJson(const SubLine &s)
{
	QJsonObject o{{"a", s.a}, {"b", s.b}, {"texte", s.text}};
	if (!s.words.isEmpty())
		o["mots"] = wordsJson(s.words);
	return o;
}

static SubLine subFrom(const QJsonObject &j)
{
	SubLine s{j["a"].toInteger(), j["b"].toInteger(), j["texte"].toString(), {}};
	s.words = wordsFrom(j["mots"].toArray());
	return s;
}

static QJsonObject clipJson(const Clip &c)
{
	QJsonObject j{{"id", c.id}, {"genre", c.kind}, {"media", c.mediaId}, {"piste", c.track}, {"debut", c.start},
		      {"in", c.in}, {"out", c.out}, {"vitesse", c.speed}, {"inverse", c.reverse},
		      {"ralentiFluide", c.smoothSlow}, {"lien", c.link}, {"multicam", c.multicam}, {"sequence", c.sequence}, {"transform", xfJson(c.xf)},
		      {"transformFin", xfJson(c.xfEnd)}, {"anime", c.animated}, {"cles", keysJson(c.keys)}, {"transition", c.transition},
		      {"transitionMs", c.transitionMs}, {"entree", c.animIn}, {"sortie", c.animOut},
		      {"entreeMs", c.animInMs}, {"sortieMs", c.animOutMs}, {"volume", c.volume},
		      {"fonduEntree", c.fadeIn}, {"fonduSortie", c.fadeOut}, {"muet", c.muted}, {"texte", c.text},
		      {"sousTexte", c.subtext}, {"style", c.style}, {"couleur", c.color}, {"couleur2", c.color2},
		      {"couleurTexte", c.textColor}};
	const Grade &g = c.grade;
	j["etalonnage"] = QJsonObject{{"look", g.look}, {"dosage", g.lookAmount}, {"exposition", g.exposure},
				      {"contraste", g.contrast}, {"saturation", g.saturation},
				      {"temperature", g.temperature}, {"teinte", g.tint}, {"lift", arr3(g.lift)},
				      {"gamma", arr3(g.gamma)}, {"gain", arr3(g.gain)}, {"finition", g.finish},
				      {"egaliserGain", arr3(g.matchGain)}, {"egaliserLift", arr3(g.matchLift)}};
	if (g.hasCurves()) {
		QJsonArray cv;
		for (const QVector<QPointF> &curve : g.curves) {
			QJsonArray pts;
			for (const QPointF &pt : curve)
				pts.append(QJsonArray{pt.x(), pt.y()});
			cv.append(pts);
		}
		QJsonObject e = j["etalonnage"].toObject();
		e["courbes"] = cv;
		j["etalonnage"] = e;
	}
	if (!c.fx.isNeutral())
		j["sonFx"] = fxJson(c.fx);
	if (c.key.on)
		j["incrustation"] = QJsonObject{{"couleur", c.key.color}, {"tolerance", c.key.tolerance}, {"douceur", c.key.softness},
						{"debordement", c.key.spill}};
	if (c.stab.on || !c.stab.path.isEmpty()) {
		QJsonArray sp;
		for (const Stabilize::Point &pt : c.stab.path)
			sp.append(QJsonArray{pt.t, pt.dx, pt.dy, pt.rot});
		QJsonArray mv;
		for (const Stabilize::Point &pt : c.stab.motion)
			mv.append(QJsonArray{pt.t, pt.dx, pt.dy, pt.rot});
		j["stabilisation"] = QJsonObject{{"active", c.stab.on}, {"lissage", c.stab.smooth}, {"zoom", c.stab.zoom}, {"chemin", sp},
						 {"mouvement", mv}};
	}
	const Qualifier &q = c.qualifier;
	if (q.on)
		j["qualificateur"] = QJsonObject{{"teinte", q.hue}, {"largeur", q.hueWidth}, {"satMin", q.satMin}, {"satMax", q.satMax},
						 {"lumMin", q.lumMin}, {"lumMax", q.lumMax}, {"douceur", q.softness}, {"inverse", q.invert},
						 {"exposition", q.exposure}, {"saturation", q.saturation}, {"decalage", q.hueShift},
						 {"chaleur", q.warmth}};
	const Window &w = c.window;
	j["fenetre"] = QJsonObject{{"forme", w.shape}, {"cx", w.cx}, {"cy", w.cy}, {"l", w.w}, {"h", w.h},
				   {"angle", w.angle}, {"douceur", w.feather}, {"inverse", w.invert},
				   {"exposition", w.exposure}, {"saturation", w.saturation}, {"chaleur", w.warmth},
				   {"flou", w.blur}};
	if (!w.track.isEmpty()) {
		QJsonArray tr;
		for (const Window::TrackPoint &tp : w.track)
			tr.append(QJsonArray{tp.t, tp.cx, tp.cy});
		QJsonObject f = j["fenetre"].toObject();
		f["suivi"] = tr;
		j["fenetre"] = f;
	}
	QJsonArray fx;
	for (const Effect &e : c.effects)
		fx.append(QJsonObject{{"id", e.id}, {"dosage", e.amount}});
	j["effets"] = fx;
	return j;
}

static Clip clipFrom(const QJsonObject &j)
{
	Clip c;
	c.id = j["id"].toString();
	c.kind = j["genre"].toString("media");
	c.mediaId = j["media"].toString();
	c.track = j["piste"].toInt();
	c.start = j["debut"].toInteger();
	c.in = j["in"].toInteger();
	c.out = j["out"].toInteger();
	c.speed = j["vitesse"].toDouble(1);
	c.reverse = j["inverse"].toBool();
	c.multicam = j["multicam"].toBool();
	c.sequence = j["sequence"].toString();
	c.smoothSlow = j["ralentiFluide"].toBool(true);
	c.link = j["lien"].toString();
	c.xf = xfFrom(j["transform"].toObject());
	c.xfEnd = xfFrom(j["transformFin"].toObject());
	for (const QJsonValue &kv : j["cles"].toArray()) {
		const QJsonObject ko = kv.toObject();
		Keyframe k;
		k.t = ko["t"].toInteger();
		k.xf = xfFrom(ko["transform"].toObject());
		k.volume = ko["volume"].toDouble(-1);
		k.ease = ko["courbe"].toString("doux");
		c.keys.push_back(k);
	}
	c.animated = j["anime"].toBool();
	c.transition = j["transition"].toString();
	c.transitionMs = j["transitionMs"].toInteger();
	c.animIn = j["entree"].toString();
	c.animOut = j["sortie"].toString();
	c.animInMs = j["entreeMs"].toInteger(600);
	c.animOutMs = j["sortieMs"].toInteger(500);
	c.volume = j["volume"].toDouble(1);
	c.fadeIn = j["fonduEntree"].toInteger();
	c.fadeOut = j["fonduSortie"].toInteger();
	c.muted = j["muet"].toBool();
	c.text = j["texte"].toString();
	c.subtext = j["sousTexte"].toString();
	c.style = j["style"].toString();
	c.color = j["couleur"].toString("#0d1b4c");
	c.color2 = j["couleur2"].toString("#2a5bd7");
	c.textColor = j["couleurTexte"].toString("#ffffff");
	const QJsonObject g = j["etalonnage"].toObject();
	c.grade.look = g["look"].toString();
	c.grade.lookAmount = g["dosage"].toDouble(1);
	c.grade.exposure = g["exposition"].toDouble();
	c.grade.contrast = g["contraste"].toDouble();
	c.grade.saturation = g["saturation"].toDouble();
	c.grade.temperature = g["temperature"].toDouble();
	c.grade.tint = g["teinte"].toDouble();
	read3(g["lift"], c.grade.lift);
	read3(g["gamma"], c.grade.gamma);
	read3(g["gain"], c.grade.gain);
	c.grade.finish = g["finition"].toDouble(1);
	if (g.contains("egaliserGain")) {
		read3(g["egaliserGain"], c.grade.matchGain);
		read3(g["egaliserLift"], c.grade.matchLift);
	}
	const QJsonArray cv = g["courbes"].toArray();
	for (int k = 0; k < 4 && k < cv.size(); ++k)
		for (const QJsonValue &pt : cv[k].toArray())
			c.grade.curves[k].push_back(QPointF(pt.toArray()[0].toDouble(), pt.toArray()[1].toDouble()));
	if (j.contains("sonFx"))
		c.fx = fxFrom(j["sonFx"].toObject());
	const QJsonObject ko = j["incrustation"].toObject();
	if (!ko.isEmpty()) {
		c.key.on = true;
		c.key.color = ko["couleur"].toString("#00b140");
		c.key.tolerance = ko["tolerance"].toDouble(0.3);
		c.key.softness = ko["douceur"].toDouble(0.15);
		c.key.spill = ko["debordement"].toDouble(0.6);
	}
	const QJsonObject so = j["stabilisation"].toObject();
	if (!so.isEmpty()) {
		c.stab.on = so["active"].toBool();
		c.stab.smooth = so["lissage"].toDouble(0.6);
		c.stab.zoom = so["zoom"].toDouble(1.06);
		for (const QJsonValue &v : so["chemin"].toArray()) {
			const QJsonArray a = v.toArray();
			c.stab.path.push_back({a[0].toInteger(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()});
		}
		for (const QJsonValue &v : so["mouvement"].toArray()) {
			const QJsonArray a = v.toArray();
			c.stab.motion.push_back({a[0].toInteger(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()});
		}
	}
	const QJsonObject qo = j["qualificateur"].toObject();
	if (!qo.isEmpty()) {
		Qualifier &q = c.qualifier;
		q.on = true;
		q.hue = qo["teinte"].toDouble(25);
		q.hueWidth = qo["largeur"].toDouble(30);
		q.satMin = qo["satMin"].toDouble(0.15);
		q.satMax = qo["satMax"].toDouble(1);
		q.lumMin = qo["lumMin"].toDouble(0.1);
		q.lumMax = qo["lumMax"].toDouble(0.95);
		q.softness = qo["douceur"].toDouble(0.5);
		q.invert = qo["inverse"].toBool();
		q.exposure = qo["exposition"].toDouble();
		q.saturation = qo["saturation"].toDouble();
		q.hueShift = qo["decalage"].toDouble();
		q.warmth = qo["chaleur"].toDouble();
	}
	const QJsonObject w = j["fenetre"].toObject();
	c.window.shape = w["forme"].toString();
	c.window.cx = w["cx"].toDouble(0.5);
	c.window.cy = w["cy"].toDouble(0.5);
	c.window.w = w["l"].toDouble(0.5);
	c.window.h = w["h"].toDouble(0.6);
	c.window.angle = w["angle"].toDouble();
	c.window.feather = w["douceur"].toDouble(0.35);
	c.window.invert = w["inverse"].toBool();
	c.window.exposure = w["exposition"].toDouble();
	c.window.saturation = w["saturation"].toDouble();
	c.window.warmth = w["chaleur"].toDouble();
	c.window.blur = w["flou"].toDouble();
	for (const QJsonValue &tv : w["suivi"].toArray()) {
		const QJsonArray a = tv.toArray();
		c.window.track.push_back({a[0].toInteger(), a[1].toDouble(), a[2].toDouble()});
	}
	for (const QJsonValue &e : j["effets"].toArray())
		c.effects.push_back({e.toObject()["id"].toString(), e.toObject()["dosage"].toDouble(0.5)});
	return c;
}

QJsonObject Project::toJson() const
{
	QJsonObject o;
	o["nom"] = name;
	o["largeur"] = width;
	o["hauteur"] = height;
	o["ips"] = fps;
	o["format"] = format;
	o["sousTitresIncrustes"] = burnSubtitles;
	o["styleSousTitres"] = subtitleStyle;
	QJsonArray ms;
	for (const Media &m : media)
		ms.append(QJsonObject{{"id", m.id}, {"fichier", m.path}, {"type", int(m.kind)}, {"duree", m.durationMs},
				      {"l", m.width}, {"h", m.height}, {"ips", m.fps}, {"son", m.hasAudio},
				      {"synchro", m.syncMs}});
	o["medias"] = ms;
	if (!recording.isEmpty())
		o["enregistrement"] = recording;
	if (!angles.isEmpty()) {
		o["programme"] = programMedia;
		o["angles"] = QJsonArray::fromStringList(angles);
	}
	QJsonArray cs;
	for (const Clip &c : clips)
		cs.append(clipJson(c));
	o["clips"] = cs;
	QJsonArray ss;
	for (const SubLine &s : subtitles)
		ss.append(subJson(s));
	o["sousTitres"] = ss;
	if (!transcripts.isEmpty()) {
		QJsonObject tr;
		for (auto it = transcripts.begin(); it != transcripts.end(); ++it)
			if (!it.value().isEmpty())
				tr[it.key()] = wordsJson(it.value());
		o["transcriptions"] = tr;
	}
	QJsonArray rs;
	for (const Repere &r : reperes)
		rs.append(QJsonObject{{"ms", r.ms}, {"genre", r.kind}, {"titre", r.title}});
	o["reperes"] = rs;
	o["pistes"] = QJsonObject{{"video", videoTracks}, {"son", audioTracks}};
	o["timeline"] = QJsonObject{{"id", timelineId}, {"nom", timelineName}};
	QJsonArray tls;
	for (const Timeline &t : timelines) {
		QJsonArray tc, ts, tr;
		for (const Clip &c : t.clips)
			tc.append(clipJson(c));
		for (const SubLine &x : t.subtitles)
			ts.append(subJson(x));
		for (const Repere &r : t.reperes)
			tr.append(QJsonObject{{"ms", r.ms}, {"genre", r.kind}, {"titre", r.title}});
		tls.append(QJsonObject{{"id", t.id}, {"nom", t.name}, {"clips", tc}, {"sousTitres", ts}, {"reperes", tr},
				       {"pistes", QJsonObject{{"video", t.videoTracks}, {"son", t.audioTracks}}}});
	}
	if (!tls.isEmpty())
		o["timelines"] = tls;
	QJsonObject mx;
	for (auto it = mixer.cbegin(); it != mixer.cend(); ++it) {
		const TrackMix &t = it.value();
		mx[trackName(it.key())] = QJsonObject{{"gainDb", t.gainDb}, {"pan", t.pan}, {"muet", t.mute}, {"solo", t.solo},
						      {"role", t.role}, {"fx", fxJson(t.fx)}};
	}
	if (!mx.isEmpty())
		o["mixeur"] = mx;
	o["master"] = QJsonObject{{"ducking", master.duck}, {"duckingDb", master.duckDb}, {"cibleLufs", master.target},
				  {"normaliser", master.normalize}, {"gainDb", master.gainDb}};
	return o;
}

Project Project::fromJson(const QJsonObject &o)
{
	Project p;
	p.name = o["nom"].toString();
	p.width = o["largeur"].toInt(1920);
	p.height = o["hauteur"].toInt(1080);
	p.fps = o["ips"].toDouble(30);
	p.format = o["format"].toString("16:9");
	p.burnSubtitles = o["sousTitresIncrustes"].toBool();
	p.subtitleStyle = o["styleSousTitres"].toString("bandeau");
	for (const QJsonValue &v : o["medias"].toArray()) {
		const QJsonObject j = v.toObject();
		Media m;
		m.id = j["id"].toString();
		m.path = j["fichier"].toString();
		m.kind = Media::Kind(j["type"].toInt());
		m.durationMs = j["duree"].toInteger();
		m.width = j["l"].toInt();
		m.height = j["h"].toInt();
		m.fps = j["ips"].toDouble();
		m.hasAudio = j["son"].toBool();
		m.syncMs = j["synchro"].toInteger();
		p.media.push_back(m);
	}
	p.programMedia = o["programme"].toString();
	p.recording = o["enregistrement"].toString();
	for (const QJsonValue &v : o["angles"].toArray())
		p.angles.push_back(v.toString());
	for (const QJsonValue &v : o["clips"].toArray())
		p.clips.push_back(clipFrom(v.toObject()));
	for (const QJsonValue &v : o["sousTitres"].toArray())
		p.subtitles.push_back(subFrom(v.toObject()));
	const QJsonObject tr = o["transcriptions"].toObject();
	for (auto it = tr.begin(); it != tr.end(); ++it)
		p.transcripts[it.key()] = wordsFrom(it.value().toArray());
	for (const QJsonValue &v : o["reperes"].toArray()) {
		const QJsonObject j = v.toObject();
		p.reperes.push_back({j["ms"].toInteger(), j["genre"].toString(), j["titre"].toString()});
	}
	// Projects from before unlimited tracks kept A1-A3 as tracks 3-5.
	const bool oldTracks = !o.contains("pistes");
	auto migrate = [oldTracks](QVector<Clip> &cs) {
		if (oldTracks)
			for (Clip &c : cs)
				if (c.track >= 3 && c.track < 6)
					c.track = kA1 + c.track - 3;
	};
	migrate(p.clips);
	const QJsonObject pt = o["pistes"].toObject();
	p.videoTracks = std::clamp(pt["video"].toInt(kDefaultTracks), 1, int(kMaxTracks));
	p.audioTracks = std::clamp(pt["son"].toInt(kDefaultTracks), 1, int(kMaxTracks));
	const QJsonObject tl = o["timeline"].toObject();
	p.timelineId = tl["id"].toString("t1");
	p.timelineName = tl["nom"].toString(QStringLiteral("Montage principal"));
	for (const QJsonValue &v : o["timelines"].toArray()) {
		const QJsonObject j = v.toObject();
		Timeline t;
		t.id = j["id"].toString();
		t.name = j["nom"].toString();
		for (const QJsonValue &c : j["clips"].toArray())
			t.clips.push_back(clipFrom(c.toObject()));
		for (const QJsonValue &x : j["sousTitres"].toArray())
			t.subtitles.push_back(subFrom(x.toObject()));
		for (const QJsonValue &r : j["reperes"].toArray())
			t.reperes.push_back({r["ms"].toInteger(), r["genre"].toString(), r["titre"].toString()});
		const QJsonObject tp = j["pistes"].toObject();
		t.videoTracks = std::clamp(tp["video"].toInt(kDefaultTracks), 1, int(kMaxTracks));
		t.audioTracks = std::clamp(tp["son"].toInt(kDefaultTracks), 1, int(kMaxTracks));
		if (!t.id.isEmpty())
			p.timelines.push_back(t);
	}
	const QJsonObject mx = o["mixeur"].toObject();
	for (auto it = mx.begin(); it != mx.end(); ++it) {
		const QString k = it.key(); // "A1"...
		const int n = k.mid(1).toInt();
		if (!k.startsWith('A') || n < 1)
			continue;
		const QJsonObject j = it.value().toObject();
		TrackMix t;
		t.gainDb = j["gainDb"].toDouble();
		t.pan = j["pan"].toDouble();
		t.mute = j["muet"].toBool();
		t.solo = j["solo"].toBool();
		t.role = j["role"].toString();
		t.fx = fxFrom(j["fx"].toObject());
		p.mixer[kA1 + n - 1] = t;
	}
	const QJsonObject ms = o["master"].toObject();
	if (!ms.isEmpty()) {
		p.master.duck = ms["ducking"].toBool(true);
		p.master.duckDb = ms["duckingDb"].toDouble(-12);
		p.master.target = ms["cibleLufs"].toDouble(-14);
		p.master.normalize = ms["normaliser"].toBool(true);
		p.master.gainDb = ms["gainDb"].toDouble();
	}
	p.fitTracks();
	return p;
}

// --- Tracks and timelines -------------------------------------------------------------------

void Project::fitTracks()
{
	for (const Clip &c : clips) {
		if (isVideoTrack(c.track))
			videoTracks = std::max(videoTracks, c.track + 1);
		else if (isAudioTrack(c.track))
			audioTracks = std::max(audioTracks, c.track - kA1 + 1);
	}
}

bool Project::addTrack(bool audio)
{
	int &n = audio ? audioTracks : videoTracks;
	if (n >= kMaxTracks)
		return false;
	++n;
	return true;
}

bool Project::removeLastTrack(bool audio)
{
	int &n = audio ? audioTracks : videoTracks;
	if (n <= 1)
		return false;
	const int t = audio ? kA1 + n - 1 : n - 1;
	for (const Clip &c : clips)
		if (c.track == t)
			return false;
	--n;
	return true;
}

QVector<Named> Project::timelineList() const
{
	QVector<Named> out{{timelineId, timelineName}};
	for (const Timeline &t : timelines)
		out.push_back({t.id, t.name});
	std::sort(out.begin(), out.end(), [](const Named &a, const Named &b) {
		const int na = a.id.mid(1).toInt(), nb = b.id.mid(1).toInt();
		return na != nb ? na < nb : a.id < b.id;
	});
	return out;
}

QString Project::timelineNameOf(const QString &id) const
{
	if (id == timelineId)
		return timelineName;
	for (const Timeline &t : timelines)
		if (t.id == id)
			return t.name;
	return {};
}

QString Project::addTimeline(const QString &name, bool copyOpen)
{
	Timeline t;
	t.id = newId("t");
	t.name = name;
	if (copyOpen) {
		t.clips = clips;
		t.subtitles = subtitles;
		t.reperes = reperes;
		t.videoTracks = videoTracks;
		t.audioTracks = audioTracks;
		// Clip ids stay unique across the project.
		QHash<QString, QString> ids;
		for (Clip &c : t.clips) {
			const QString fresh = c.id + "_" + t.id;
			ids[c.id] = fresh;
			c.id = fresh;
		}
		for (Clip &c : t.clips)
			if (!c.link.isEmpty())
				c.link = ids.value(c.link, c.link);
	}
	timelines.push_back(t);
	return t.id;
}

bool Project::openTimeline(const QString &id)
{
	if (id == timelineId)
		return true;
	for (int i = 0; i < timelines.size(); ++i) {
		if (timelines[i].id != id)
			continue;
		Timeline cur;
		cur.id = timelineId;
		cur.name = timelineName;
		cur.clips = clips;
		cur.subtitles = subtitles;
		cur.reperes = reperes;
		cur.videoTracks = videoTracks;
		cur.audioTracks = audioTracks;
		const Timeline next = timelines[i];
		timelines[i] = cur;
		timelineId = next.id;
		timelineName = next.name;
		clips = next.clips;
		subtitles = next.subtitles;
		reperes = next.reperes;
		videoTracks = next.videoTracks;
		audioTracks = next.audioTracks;
		fitTracks();
		return true;
	}
	return false;
}

bool Project::renameTimeline(const QString &id, const QString &name)
{
	if (name.trimmed().isEmpty())
		return false;
	if (id == timelineId) {
		timelineName = name.trimmed();
		return true;
	}
	for (Timeline &t : timelines)
		if (t.id == id) {
			t.name = name.trimmed();
			return true;
		}
	return false;
}

bool Project::removeTimeline(const QString &id)
{
	if (id == timelineId)
		return false;
	auto uses = [&id](const QVector<Clip> &cs) {
		for (const Clip &c : cs)
			if (c.kind == "sequence" && c.sequence == id)
				return true;
		return false;
	};
	if (uses(clips))
		return false;
	for (const Timeline &t : timelines)
		if (uses(t.clips))
			return false;
	for (int i = 0; i < timelines.size(); ++i)
		if (timelines[i].id == id) {
			timelines.remove(i);
			return true;
		}
	return false;
}

Project Project::withTimeline(const QString &id) const
{
	Project p = *this; // implicitly shared, so cheap
	p.openTimeline(id);
	return p;
}

qint64 Project::timelineDuration(const QString &id) const
{
	if (id == timelineId)
		return duration();
	for (const Timeline &t : timelines)
		if (t.id == id) {
			qint64 d = 0;
			for (const Clip &c : t.clips)
				d = std::max(d, c.end());
			return d;
		}
	return 0;
}

bool Project::wouldLoop(const QString &id) const
{
	// Does `id` contain the open timeline, directly or deeper?
	QStringList todo{id}, seen;
	while (!todo.isEmpty()) {
		const QString cur = todo.takeFirst();
		if (cur == timelineId)
			return true;
		if (seen.contains(cur))
			continue;
		seen << cur;
		for (const Timeline &t : timelines)
			if (t.id == cur)
				for (const Clip &c : t.clips)
					if (c.kind == "sequence")
						todo << c.sequence;
	}
	return false;
}

QString Project::addSequence(const QString &id, int track, qint64 start)
{
	if (id == timelineId || wouldLoop(id) || timelineNameOf(id).isEmpty())
		return {};
	const qint64 len = timelineDuration(id);
	if (len <= 0)
		return {};
	if (!isVideoTrack(track))
		track = 0;
	if (start < 0) {
		start = 0;
		for (const Clip &c : clips)
			if (c.track == track)
				start = std::max(start, c.end());
	}
	Clip c;
	c.id = newId("c");
	c.kind = "sequence";
	c.sequence = id;
	c.track = track;
	c.start = start;
	c.in = 0;
	c.out = len;
	clips.push_back(c);
	bool sound = false;
	const Project inner = withTimeline(id);
	for (const Clip &o : inner.clips)
		sound |= isAudioTrack(o.track) && (o.kind == "sequence" || o.kind == "media");
	if (sound) {
		Clip a = c;
		a.id = newId("c");
		a.track = kA1;
		a.link = c.id;
		clips.back().link = c.id;
		clips.push_back(a);
	}
	fitTracks();
	return c.id;
}

QString Project::nest(qint64 a, qint64 b, const QString &name)
{
	if (b - a < 40)
		return {};
	for (int k = 0; k < clips.size(); ++k) {
		if (clips[k].start < a && clips[k].end() > a)
			split(clips[k].id, a);
	}
	for (int k = 0; k < clips.size(); ++k) {
		if (clips[k].start < b && clips[k].end() > b)
			split(clips[k].id, b);
	}
	Timeline t;
	t.id = newId("t");
	t.name = name;
	t.videoTracks = videoTracks;
	t.audioTracks = audioTracks;
	int lowest = kMaxTracks;
	for (int k = int(clips.size()) - 1; k >= 0; --k) {
		const Clip &c = clips[k];
		if (c.start >= a && c.end() <= b) {
			Clip moved = c;
			moved.start -= a;
			t.clips.prepend(moved);
			if (isVideoTrack(c.track))
				lowest = std::min(lowest, c.track);
			clips.remove(k);
		}
	}
	if (t.clips.isEmpty())
		return {};
	for (const Repere &r : reperes)
		if (r.ms >= a && r.ms < b)
			t.reperes.push_back({r.ms - a, r.kind, r.title});
	timelines.push_back(t);
	const QString id = addSequence(t.id, lowest == kMaxTracks ? 0 : lowest, a);
	for (Clip &c : clips) // the nested clip keeps the whole range, gaps included
		if (c.kind == "sequence" && c.sequence == t.id && (c.id == id || c.link == id))
			c.out = b - a;
	return t.id;
}

bool Project::save(const QString &path) const
{
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(toJson()).toJson());
	return true;
}

Project Project::load(const QString &path, bool *ok)
{
	QFile f(path);
	const bool opened = f.open(QIODevice::ReadOnly);
	const QJsonDocument d = opened ? QJsonDocument::fromJson(f.readAll()) : QJsonDocument();
	if (ok)
		*ok = d.isObject();
	return fromJson(d.object());
}

// --- Catalogues ----------------------------------------------------------------------

QVector<Named> transitionIds()
{
	return {
		{"fondu", "Fondu enchaîné"},
		{"fondu_noir", "Fondu au noir"},
		{"fondu_blanc", "Fondu au blanc"},
		{"flash", "Flash lumineux"},
		{"brulure", "Brûlure de pellicule"},
		{"flou", "Fondu flou"},
		{"zoom_avant", "Zoom avant"},
		{"zoom_arriere", "Zoom arrière"},
		{"volet_gauche", "Volet vers la gauche"},
		{"volet_droite", "Volet vers la droite"},
		{"volet_haut", "Volet vers le haut"},
		{"volet_bas", "Volet vers le bas"},
		{"glisser_gauche", "Glisser depuis la droite"},
		{"glisser_droite", "Glisser depuis la gauche"},
		{"glisser_haut", "Glisser depuis le bas"},
		{"pousser_gauche", "Pousser vers la gauche"},
		{"pousser_droite", "Pousser vers la droite"},
		{"pousser_haut", "Pousser vers le haut"},
		{"iris", "Iris (cercle)"},
		{"rideau", "Rideau qui s'ouvre"},
		{"store", "Stores"},
		{"horloge", "Aiguille d'horloge"},
		{"losange", "Losange"},
		{"tourbillon", "Rotation"},
		{"dissolution", "Dissolution en grains"},
		{"diagonale", "Volet diagonal"},
	};
}

QVector<Named> effectIds()
{
	return {
		{"flou", "Flou"},
		{"nettete", "Netteté"},
		{"noir_blanc", "Noir et blanc"},
		{"sepia", "Sépia"},
		{"lueur", "Lueur (glow)"},
		{"grain", "Grain de film"},
		{"vignette", "Vignette"},
		{"bandes_cinema", "Bandes cinéma"},
		{"aberration", "Aberration chromatique"},
		{"tremblement", "Caméra à l'épaule"},
		{"miroir", "Miroir"},
		{"pixels", "Pixellisation"},
		{"vhs", "Cassette VHS"},
		{"fuite_lumiere", "Fuite de lumière"},
	};
}

QVector<Named> animationIds()
{
	return {
		{"fondu", "Fondu"},
		{"glisser_gauche", "Glisse depuis la gauche"},
		{"glisser_droite", "Glisse depuis la droite"},
		{"glisser_haut", "Monte du bas"},
		{"glisser_bas", "Descend du haut"},
		{"zoom", "Zoom (grandit)"},
		{"zoom_inverse", "Zoom (rétrécit)"},
		{"rebond", "Rebond"},
		{"tourner", "Rotation"},
		{"flou", "Mise au point"},
	};
}

QVector<Named> titleStyles()
{
	return {
		{"cinema", "Cinéma (lettres espacées)"},
		{"bandeau", "Bandeau dégradé"},
		{"pastille", "Pastille"},
		{"machine", "Machine à écrire"},
		{"grand", "Grand titre centré"},
		{"chapitre", "Chapitre"},
		{"citation", "Citation"},
		{"generique", "Générique de fin"},
	};
}

QVector<Named> introTemplates()
{
	return {
		{"logo_lumiere", "Logo dans la lumière"},
		{"titre_cinema", "Titre cinéma"},
		{"degrade", "Dégradé StudioSpace"},
		{"rideau", "Rideau qui s'ouvre"},
		{"compte", "Compte à rebours"},
		{"lignes", "Lignes qui se croisent"},
	};
}

QString nameIn(const QVector<Named> &list, const QString &id)
{
	for (const Named &n : list)
		if (n.id == id)
			return n.name;
	return id;
}

} // namespace edit
