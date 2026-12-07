#include "editbridge.h"
#include "core/appsettings.h"
#include "ui/i18n.h"
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>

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
	return p;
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
