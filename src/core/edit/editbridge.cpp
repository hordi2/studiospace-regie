#include "editbridge.h"
#include "editai.h"
#include "mediareader.h"
#include "core/appsettings.h"
#include "ui/i18n.h"
#include <QFile>
#include <QHash>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <vector>

namespace edit {

static QString sibling(const QString &file, const QString &suffix)
{
	const QFileInfo fi(file);
	return fi.absolutePath() + "/" + fi.completeBaseName() + suffix;
}

QVector<SubLine> readSrt(const QString &path)
{
	QVector<SubLine> out;
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
		return out;
	static const QRegularExpression timeRx(
		R"((\d+):(\d+):(\d+)[,.](\d+)\s*-->\s*(\d+):(\d+):(\d+)[,.](\d+))");
	const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
	SubLine cur;
	bool inText = false;
	const auto flush = [&] {
		if (inText && !cur.text.trimmed().isEmpty())
			out.push_back({cur.a, cur.b, cur.text.trimmed()});
		inText = false;
		cur = SubLine();
	};
	for (QString l : lines) {
		l = l.trimmed();
		const auto m = timeRx.match(l);
		if (m.hasMatch()) {
			flush();
			const auto ms = [&](int k) {
				return ((m.captured(k).toLongLong() * 60 + m.captured(k + 1).toLongLong()) * 60 +
					m.captured(k + 2).toLongLong()) * 1000 + m.captured(k + 3).leftJustified(3, '0').left(3).toLongLong();
			};
			cur.a = ms(1);
			cur.b = ms(5);
			inText = true;
		} else if (l.isEmpty()) {
			flush();
		} else if (inText) {
			cur.text += (cur.text.isEmpty() ? "" : " ") + l;
		}
	}
	flush();
	return out;
}

// Loudness every 10 ms of [fromMs, fromMs + lenMs) of a file.
static QVector<float> envelope(const QString &path, double fromMs, double lenMs)
{
	AudioReader r;
	QVector<float> env;
	if (!r.open(path))
		return env;
	const int bins = int(lenMs / 10);
	std::vector<float> buf(480 * 2);
	env.reserve(bins);
	for (int i = 0; i < bins; ++i) {
		r.read(fromMs + i * 10.0, 480, 1.0, false, buf.data());
		double e = 0;
		for (float v : buf)
			e += double(v) * v;
		env.push_back(float(std::sqrt(e / buf.size())));
	}
	return env;
}

qint64 syncByAudio(const QString &master, const QString &other, qint64 guessMs, bool *found)
{
	if (found)
		*found = false;
	Media mo;
	if (!probe(other, mo) || !mo.hasAudio)
		return guessMs;
	const double t0 = std::min<double>(2000, mo.durationMs / 4.0);
	const double len = std::min<double>(20000, mo.durationMs - t0 - 200);
	const int search = 800; // ±8 s (a camera file can start late)
	if (len < 2000)
		return guessMs;
	const QVector<float> o = envelope(other, t0, len);
	const QVector<float> m = envelope(master, std::max(0.0, t0 + guessMs - search * 10), len + 2 * search * 10);
	const int mShift = int(std::min(0.0, t0 + guessMs - search * 10) / 10); // < 0 when clamped at 0
	if (o.size() < 100 || m.size() < o.size())
		return guessMs;
	auto stats = [](const float *x, int n, double &mean, double &sd) {
		mean = 0;
		for (int i = 0; i < n; ++i)
			mean += x[i];
		mean /= n;
		double v = 0;
		for (int i = 0; i < n; ++i)
			v += (x[i] - mean) * (x[i] - mean);
		sd = std::sqrt(v / n);
	};
	double om, osd;
	stats(o.data(), o.size(), om, osd);
	if (osd < 1e-4)
		return guessMs; // silence: nothing to match
	double best = -2;
	int bestK = 0;
	for (int k = -search; k <= search; ++k) {
		const int at = k + search + mShift;
		if (at < 0 || at + o.size() > m.size())
			continue;
		double mm, msd;
		stats(m.data() + at, o.size(), mm, msd);
		if (msd < 1e-6)
			continue;
		double c = 0;
		for (int i = 0; i < o.size(); ++i)
			c += (o[i] - om) * (m[at + i] - mm);
		c /= o.size() * osd * msd;
		if (c > best) {
			best = c;
			bestK = k;
		}
	}
	if (qEnvironmentVariableIsSet("STUDIOSPACE_SYNC_DEBUG"))
		fprintf(stderr, "sync %s: best %.2f k %d\n", qPrintable(other), best, bestK);
	if (best < 0.6)
		return guessMs;
	if (found)
		*found = true;
	return guessMs + bestK * 10;
}

// Régie transition → editing transition.
static QString editTransition(const QString &obsId)
{
	if (obsId == "cut" || obsId.isEmpty())
		return {};
	if (obsId == "slide_transition")
		return "glisser_gauche";
	if (obsId == "swipe_transition")
		return "pousser_gauche";
	if (obsId == "studiospace_zoom")
		return "zoom_avant";
	if (obsId == "studiospace_ruban")
		return "volet_droite";
	return "fondu"; // fade, logo video, T-bar
}

// The live, camera by camera (see fromRecording). Returns false when the
// recording has no camera files.
static bool buildMulticam(Project &p, const QString &recording, const QString &masterId)
{
	QFile f(sibling(recording, ".iso.json"));
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
	const QJsonArray angles = root["angles"].toArray();
	const QJsonArray prog = root["programme"].toArray();
	if (angles.isEmpty())
		return false;
	const Media *master = p.mediaById(masterId);
	const qint64 total = master->durationMs;
	const QString dir = QFileInfo(recording).absolutePath();
	QStringList angleIds; // by index of the régie log ("" when the file is missing)
	for (const QJsonValue &v : angles) {
		const QJsonObject a = v.toObject();
		const QString file = dir + "/" + a["fichier"].toString();
		QString id;
		if (QFileInfo::exists(file))
			id = p.importMedia(file);
		if (Media *m = id.isEmpty() ? nullptr : const_cast<Media *>(p.mediaById(id))) {
			const qint64 guess = qint64(a["decalage"].toDouble());
			m->syncMs = syncByAudio(recording, file, guess);
		}
		angleIds.push_back(id);
	}
	p.programMedia = masterId;
	for (const QString &id : angleIds)
		if (!id.isEmpty())
			p.angles.push_back(id);
	if (p.angles.isEmpty())
		return false;
	master = p.mediaById(masterId);
	// Segments of the programme: [ms, next ms) on air.
	struct Seg {
		qint64 a, b;
		QString media;
		Transform xf;
		QString transition;
		qint64 transitionMs;
		qint64 replayFrom = -1; // slow-motion replay: programme time shown
		double speed = 1;
	};
	QVector<Seg> segs;
	auto add = [&](qint64 a, const QJsonObject &e) {
		Seg s{a, total, masterId, {}, {}, 0};
		const int ai = e["angle"].toInt(-1);
		if (ai >= 0 && ai < angleIds.size() && !angleIds[ai].isEmpty()) {
			s.media = angleIds[ai];
			const QJsonObject vue = e["vue"].toObject();
			const double z = std::max(1.0, vue["zoom"].toDouble(1));
			s.xf.scale = z;
			s.xf.x = (0.5 - vue["cx"].toDouble(0.5)) * z;
			s.xf.y = (0.5 - vue["cy"].toDouble(0.5)) * z;
		}
		s.transition = editTransition(e["transition"].toString());
		s.transitionMs = s.transition.isEmpty() ? 0 : std::max(200, e["duree"].toInt(500));
		if (e["transition"].toString() == "manuel")
			s.transitionMs = 600;
		if (e["type"].toString() == "ralenti") {
			s.replayFrom = qint64(e["source"].toDouble());
			s.speed = std::clamp(e["vitesse"].toInt(50) / 100.0, 0.1, 1.0);
		}
		if (!segs.isEmpty() && s.replayFrom < 0 && segs.last().replayFrom < 0 && segs.last().media == s.media &&
		    segs.last().xf == s.xf)
			return; // same picture again
		// Shots changed within a few ms (or a transition centre after the
		// next cut): the later one wins, the timeline stays in order.
		if (!segs.isEmpty() && a - segs.last().a < 40) {
			s.a = segs.last().a;
			if (segs.size() > 1 && segs[segs.size() - 2].replayFrom < 0 && s.replayFrom < 0 &&
			    segs[segs.size() - 2].media == s.media && segs[segs.size() - 2].xf == s.xf) {
				segs.removeLast(); // back to the shot before: one segment
				segs.last().b = total;
				return;
			}
			segs.last() = s;
			return;
		}
		if (!segs.isEmpty())
			segs.last().b = a;
		segs.push_back(s);
	};
	if (prog.isEmpty() || qint64(prog.first().toObject()["ms"].toDouble()) > 0)
		add(0, QJsonObject{{"angle", -1}});
	for (const QJsonValue &v : prog) {
		const QJsonObject e = v.toObject();
		// A transition is centred on the cut, as in the editor.
		const qint64 ms = qint64(e["ms"].toDouble()) + e["duree"].toInt() / 2;
		add(std::clamp<qint64>(ms, 0, total), e);
	}
	for (const Seg &s : segs) {
		if (s.b - s.a < 40)
			continue;
		const Media *m = p.mediaById(s.media);
		Clip c;
		c.id = p.newId("c");
		c.mediaId = s.media;
		c.track = 0;
		c.start = s.a;
		c.in = s.a - m->syncMs;
		c.out = s.b - m->syncMs;
		if (s.replayFrom >= 0) {
			// The replay shows earlier seconds, slowed down.
			c.speed = s.speed;
			c.in = s.replayFrom - m->syncMs;
			c.out = c.in + qint64((s.b - s.a) * s.speed);
		}
		c.xf = c.xfEnd = s.xf;
		c.multicam = true;
		c.transition = segs.first().a == s.a ? QString() : s.transition;
		c.transitionMs = c.transition.isEmpty() ? 0 : s.transitionMs;
		// The camera file has no picture there: the programme instead.
		if (c.in < 0 || (m->durationMs > 0 && c.out > m->durationMs + 40)) {
			c.mediaId = masterId;
			c.in = s.replayFrom >= 0 ? s.replayFrom : s.a;
			c.out = c.in + qint64((s.b - s.a) * c.speed);
			c.xf = c.xfEnd = Transform();
		}
		p.clips.push_back(c);
	}
	// The programme sound, whole, on A1.
	if (master->hasAudio) {
		Clip a;
		a.id = p.newId("c");
		a.mediaId = masterId;
		a.track = kA1;
		a.start = 0;
		a.in = 0;
		a.out = total;
		p.clips.push_back(a);
	}
	return true;
}

Project fromRecording(const QString &recording, QString *error)
{
	Project p;
	p.name = QFileInfo(recording).completeBaseName();
	const QString id = p.importMedia(recording, error);
	if (id.isEmpty())
		return p;
	const Media *m = p.mediaById(id);
	// The canvas follows the recording (16:9 or the vertical copy).
	if (m->width > 0 && m->height > 0) {
		p.width = m->width;
		p.height = m->height;
		p.format = m->height > m->width ? "9:16" : m->width == m->height ? "1:1" : "16:9";
	}
	if (m->fps > 1)
		p.fps = std::clamp(m->fps, 24.0, 60.0);
	if (!buildMulticam(p, recording, id))
		p.addToTimeline(id, 0, 0);
	// Markers written by the régie while recording.
	QFile f(sibling(recording, ".reperes.json"));
	if (f.open(QIODevice::ReadOnly))
		for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object()["reperes"].toArray()) {
			const QJsonObject o = v.toObject();
			p.reperes.push_back({qint64(o["ms"].toDouble()), o["kind"].toString(), o["titre"].toString()});
		}
	std::sort(p.reperes.begin(), p.reperes.end(), [](const Repere &a, const Repere &b) { return a.ms < b.ms; });
	p.subtitles = readSrt(sibling(recording, ".srt"));
	// The live's subtitles are also what is said in the programme: text-based
	// editing and search work at once, before any new transcription.
	if (!p.subtitles.isEmpty())
		setTranscriptFromLines(p, id, p.subtitles);
	p.recording = recording;
	return p;
}

Project excerpt(const Project &p, qint64 a, qint64 b, const QString &name)
{
	Project q = p;
	q.name = name;
	q.recording.clear();
	q.clips.clear();
	q.subtitles.clear();
	q.reperes.clear();
	for (const Clip &c : p.clips) {
		if (c.end() <= a || c.start >= b)
			continue;
		Clip k = c;
		const qint64 s0 = std::max(c.start, a), s1 = std::min(c.end(), b);
		if (c.kind == "media" && !c.reverse) {
			k.in = c.in + qint64((s0 - c.start) * c.speed);
			k.out = k.in + qint64((s1 - s0) * c.speed);
		} else {
			k.in = 0;
			k.out = s1 - s0;
		}
		k.start = s0 - a;
		if (s0 > c.start) {
			k.transition.clear();
			k.transitionMs = 0;
		}
		q.clips.push_back(k);
	}
	for (const SubLine &l : p.subtitles)
		if (l.b > a && l.a < b)
			q.subtitles.push_back({std::max<qint64>(0, l.a - a), std::min(l.b, b) - a, l.text});
	for (const Repere &r : p.reperes)
		if (r.ms >= a && r.ms < b)
			q.reperes.push_back({r.ms - a, r.kind, r.title});
	// Sound fades in and out, like a clip cut from a longer show.
	for (Clip &c : q.clips)
		if (isAudioTrack(c.track)) {
			if (c.start == 0)
				c.fadeIn = std::max<qint64>(c.fadeIn, 300);
			if (c.end() >= b - a)
				c.fadeOut = std::max<qint64>(c.fadeOut, 700);
		}
	return q;
}

qint64 refreshFromRecording(Project &p, QString *error)
{
	if (p.recording.isEmpty() || !QFileInfo::exists(p.recording)) {
		if (error)
			*error = T("Ce montage ne vient pas d'un enregistrement de la régie.");
		return 0;
	}
	const Project fresh = fromRecording(p.recording, error);
	// Media of the recording: same files, new durations; new camera files added.
	QHash<QString, QString> idOf; // fresh id -> id in p
	for (const Media &fm : fresh.media) {
		QString id;
		for (Media &m : p.media)
			if (m.path == fm.path) {
				m.durationMs = std::max(m.durationMs, fm.durationMs);
				m.syncMs = fm.syncMs;
				id = m.id;
			}
		if (id.isEmpty()) {
			Media nm = fm;
			nm.id = p.newId("m");
			p.media.push_back(nm);
			id = nm.id;
		}
		idOf[fm.id] = id;
	}
	if (p.programMedia.isEmpty() && !fresh.programMedia.isEmpty()) {
		p.programMedia = idOf.value(fresh.programMedia);
		for (const QString &a : fresh.angles)
			p.angles.push_back(idOf.value(a));
	}
	// Where the old project stops on V1 and A1 (the recording's tracks).
	qint64 oldEnd = 0;
	for (const Clip &c : p.clips)
		if ((c.track == 0 || c.track == kA1) && c.kind == "media")
			oldEnd = std::max(oldEnd, c.end());
	qint64 added = 0;
	for (const int track : {0, int(kA1)}) {
		int last = -1;
		for (int i = 0; i < p.clips.size(); ++i)
			if (p.clips[i].track == track && p.clips[i].kind == "media" && p.clips[i].end() == oldEnd)
				last = i;
		for (const Clip &fc : fresh.clips) {
			if (fc.track != track || fc.end() <= oldEnd)
				continue;
			Clip c = fc;
			c.mediaId = idOf.value(fc.mediaId);
			c.link.clear();
			if (c.start < oldEnd) {
				// The part after the old end only.
				c.in += qint64((oldEnd - c.start) * c.speed);
				c.start = oldEnd;
				c.transition.clear();
				c.transitionMs = 0;
				// Continues the last clip seamlessly: lengthen it instead.
				if (last >= 0) {
					Clip &l = p.clips[last];
					if (l.mediaId == c.mediaId && std::abs(l.speed - c.speed) < 0.001 && !l.reverse &&
					    std::abs(l.out - c.in) < 80) {
						l.out = c.out;
						added = std::max(added, l.end() - oldEnd);
						continue;
					}
				}
			}
			c.id = p.newId("c");
			p.clips.push_back(c);
			added = std::max(added, c.end() - oldEnd);
		}
	}
	// Markers and subtitles written by the régie since.
	if (fresh.reperes.size() >= p.reperes.size())
		p.reperes = fresh.reperes;
	if (fresh.subtitles.size() > p.subtitles.size())
		p.subtitles = fresh.subtitles;
	for (auto it = fresh.transcripts.begin(); it != fresh.transcripts.end(); ++it) {
		const QString id = idOf.value(it.key(), it.key());
		if (it.value().size() > p.transcripts.value(id).size())
			p.transcripts[id] = it.value();
	}
	return added;
}

QString logoFile()
{
	const QString path = appsettings::folder() + "/logo_studiospace.png";
	if (!QFile::exists(path)) {
		QImage logo(":/images/logo_bleu_texteblanc_capsule.png");
		if (logo.isNull())
			return QString();
		logo.save(path);
	}
	return path;
}

Project forPost(const QString &clip, const PostOptions &o, QString *error)
{
	Project p;
	p.name = o.title.isEmpty() ? QFileInfo(clip).completeBaseName() : o.title;
	p.fps = 30;
	p.setFormat(o.format, o.shortSide);
	const QString id = p.importMedia(clip, error);
	if (id.isEmpty())
		return p;
	const Media *m = p.mediaById(id);
	if (m->fps > 1)
		p.fps = std::clamp(m->fps, 24.0, 60.0);
	const QString vid = p.addToTimeline(id, 0, 0);
	if (Clip *c = p.clipById(vid)) {
		c->grade.look = o.look;
		c->animIn = "fondu";
		c->animInMs = 400;
	}
	const qint64 len = p.duration();
	// Sound fades in and out, like a clip cut from a longer show.
	for (Clip &c : p.clips)
		if (isAudioTrack(c.track)) {
			c.fadeIn = 250;
			c.fadeOut = 600;
		}
	if (!o.title.trimmed().isEmpty() && len > 2500) {
		Clip t;
		t.id = p.newId("c");
		t.kind = "titre";
		t.style = o.titleStyle;
		t.text = o.title.trimmed();
		t.track = 2;
		t.start = 300;
		t.in = 0;
		t.out = std::min<qint64>(3800, len - 300);
		// Up top, under the logo: the subtitles keep the bottom of the picture.
		t.xf.y = p.height > p.width ? -0.50 : -0.56;
		t.xfEnd = t.xf;
		p.clips.push_back(t);
	}
	if (o.logo) {
		const QString logo = o.logoPath.isEmpty() ? logoFile() : o.logoPath;
		const QString lid = logo.isEmpty() ? QString() : p.importMedia(logo);
		if (!lid.isEmpty()) {
			const Media *lm = p.mediaById(lid);
			const QString cid = p.addToTimeline(lid, 1, 0);
			if (Clip *c = p.clipById(cid)) {
				c->out = len;
				// A small capsule in the top right corner, inside the safe area of the apps.
				const bool tall = p.height > p.width;
				const double scale = tall ? 0.30 : 0.15;
				const double lw = std::max(1, lm->width), lh = std::max(1, lm->height);
				// Overlays are drawn whole (contain): width fraction = scale when the logo is wide.
				const double wf = scale * std::min(1.0, (lw / lh) / (double(p.width) / p.height));
				const double hf = wf * (lh / lw) * (double(p.width) / p.height);
				c->xf.scale = scale;
				c->xf.x = 0.5 - wf / 2 - (tall ? 0.06 : 0.035);
				c->xf.y = -0.5 + hf / 2 + (tall ? 0.07 : 0.05);
				c->xf.opacity = 0.92;
				c->animIn = "fondu";
				c->animInMs = 500;
			}
		}
	}
	p.subtitles = o.lines;
	p.burnSubtitles = o.burnSubtitles && !o.lines.isEmpty();
	p.subtitleStyle = "bandeau";
	return p;
}

int removeCutPassages(Project &p)
{
	QVector<qint64> marks;
	for (const Repere &r : std::as_const(p.reperes))
		if (r.kind == "couper")
			marks << r.ms;
	std::sort(marks.begin(), marks.end());
	if (marks.isEmpty())
		return 0;
	QVector<QPair<qint64, qint64>> ranges;
	const qint64 dur = p.duration();
	for (int i = 0; i < marks.size(); i += 2) {
		const qint64 a = marks[i];
		const qint64 b = i + 1 < marks.size() ? marks[i + 1] : std::min(dur, a + 10000);
		if (b - a > 100)
			ranges.push_back({a, b});
	}
	// Last passage first: the earlier times stay valid while we work.
	for (int k = int(ranges.size()) - 1; k >= 0; --k) {
		const qint64 a = ranges[k].first, b = ranges[k].second, len = b - a;
		for (const qint64 at : {b, a}) {
			QStringList ids;
			for (const Clip &c : std::as_const(p.clips))
				if (c.start < at && c.end() > at && c.link.isEmpty())
					ids << c.id;
			// Linked pairs: split once through the video, the sound follows.
			QStringList links;
			for (const Clip &c : std::as_const(p.clips))
				if (c.start < at && c.end() > at && !c.link.isEmpty() && !links.contains(c.link)) {
					links << c.link;
					ids << c.id;
				}
			for (const QString &id : std::as_const(ids))
				p.split(id, at);
		}
		for (int i = int(p.clips.size()) - 1; i >= 0; --i) {
			const Clip &c = p.clips[i];
			if (c.start >= a - 15 && c.end() <= b + 15)
				p.clips.removeAt(i);
		}
		for (Clip &c : p.clips)
			if (c.start >= b - 15)
				c.start -= len;
		for (int i = int(p.reperes.size()) - 1; i >= 0; --i) {
			Repere &r = p.reperes[i];
			if (r.ms >= a && r.ms <= b && r.kind == "couper")
				p.reperes.removeAt(i);
			else if (r.ms > b)
				r.ms -= len;
			else if (r.ms > a)
				r.ms = a;
		}
		for (int i = int(p.subtitles.size()) - 1; i >= 0; --i) {
			SubLine &s = p.subtitles[i];
			if (s.a >= a && s.b <= b)
				p.subtitles.removeAt(i);
			else if (s.a >= b) {
				s.a -= len;
				s.b -= len;
			} else if (s.b > a)
				s.b = std::max(s.a + 300, a);
		}
	}
	return int(ranges.size());
}

static QString chapterTime(qint64 ms, bool hours)
{
	const qint64 s = ms / 1000;
	if (hours)
		return QString("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
	return QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

QString youtubeChapters(const QVector<Repere> &reperes, qint64 durationMs)
{
	QVector<Repere> ch;
	for (const Repere &r : reperes)
		if (r.kind == "chapitre")
			ch << r;
	std::sort(ch.begin(), ch.end(), [](const Repere &a, const Repere &b) { return a.ms < b.ms; });
	if (ch.isEmpty() || ch.first().ms >= 10000)
		ch.prepend({0, "chapitre", T("Début")});
	else
		ch.first().ms = 0; // YouTube wants the first chapter at 0:00
	qint64 last = ch.last().ms;
	const bool hours = std::max(last, durationMs) >= 3600000;
	QStringList out;
	qint64 prev = -10000;
	for (const Repere &r : std::as_const(ch)) {
		if (r.ms - prev < 10000)
			continue; // chapters last at least 10 seconds
		prev = r.ms;
		out << chapterTime(r.ms, hours) + " " + (r.title.isEmpty() ? T("Chapitre") : r.title);
	}
	return out.join('\n');
}

} // namespace edit
