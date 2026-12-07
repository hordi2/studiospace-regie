#include "editdemo.h"
#include "editexport.h"
#include "editproject.h"
#include "editrender.h"
#include "edittrack.h"
#include "editaudio.h"
#include <cmath>
#include <QDir>
#include <QFileInfo>
#include <QElapsedTimer>
#include <cstdio>

namespace edit {

// High-frequency shake: RMS of the motion minus its smoothed path (pixels on a 1000 px frame).
static double jitterRms(const QVector<Stabilize::Point> &motion)
{
	if (motion.size() < 3)
		return 0;
	QVector<Stabilize::Point> path = motion;
	double x = 0, y = 0;
	for (Stabilize::Point &q : path) {
		x += q.dx;
		y += q.dy;
		q.dx = x;
		q.dy = y;
	}
	double s = 0;
	for (int i = 1; i + 1 < path.size(); ++i) {
		const double ax = path[i].dx - (path[i - 1].dx + path[i + 1].dx) / 2;
		const double ay = path[i].dy - (path[i - 1].dy + path[i + 1].dy) / 2;
		s += ax * ax + ay * ay;
	}
	return std::sqrt(s / (path.size() - 2)) * 1000;
}

int runKeyStabTest(const QString &dir, const QStringList &files)
{
	if (files.size() < 3) {
		printf("il faut : vidéo qui tremble, vidéo fond vert, photo de fond\n");
		return 1;
	}
	QDir().mkpath(dir);
	int bad = 0;
	{
		Project p;
		p.fps = 30;
		p.setFormat("16:9", 720);
		const QString id = p.importMedia(files[0]);
		if (id.isEmpty())
			return 1;
		const QString cid = p.addToTimeline(id, 0, 0);
		Clip *c = p.clipById(cid);
		const QVector<Stabilize::Point> m = measureShake(p, *c);
		const double before = jitterRms(m);
		c->stab.on = true;
		c->stab.motion = m;
		c->stab.path = stabilizePath(m, c->stab.smooth);
		c->stab.zoom = 1.12;
		ExportSettings s;
		s.path = dir + "/stabilise.mp4";
		const ExportResult r = exportProject(p, s);
		printf("stabilisation : %d mesures, export %s\n", int(m.size()), r.ok ? "ok" : qPrintable(r.error));
		Project q;
		q.fps = 30;
		q.setFormat("16:9", 720);
		const QString id2 = q.importMedia(s.path);
		const QString cid2 = q.addToTimeline(id2, 0, 0);
		const double after = jitterRms(measureShake(q, *q.clipById(cid2)));
		printf("tremblement avant %.2f  après %.2f (‰ de l'image)\n", before, after);
		if (!r.ok || after > before * 0.6)
			++bad;
		Renderer rr;
		Clip raw = *c;
		raw.stab.on = false;
		Project pr = p;
		*pr.clipById(cid) = raw;
		rr.render(pr, 2000, 960, 540).save(dir + "/stab_avant.png");
		rr.render(p, 2000, 960, 540).save(dir + "/stab_apres.png");
		p.save(dir + "/stabilisation.studiomontage");
	}
	{
		Project p;
		p.fps = 30;
		p.setFormat("16:9", 720);
		const QString bg = p.importMedia(files[2]);
		const QString fg = p.importMedia(files[1]);
		if (bg.isEmpty() || fg.isEmpty())
			return 1;
		const QString b = p.addToTimeline(bg, 0, 0);
		p.clipById(b)->out = p.clipById(b)->in + 6000;
		const QString f = p.addToTimeline(fg, 1, 0);
		Renderer rr;
		rr.render(p, 2000, 960, 540).save(dir + "/incrustation_avant.png");
		p.clipById(f)->key.on = true;
		const QImage out = rr.render(p, 2000, 960, 540);
		out.save(dir + "/incrustation_apres.png");
		p.save(dir + "/incrustation.studiomontage");
		// The green should be gone: count strongly green pixels.
		int green = 0;
		for (int y = 0; y < out.height(); y += 2)
			for (int x = 0; x < out.width(); x += 2) {
				const QRgb v = out.pixel(x, y);
				if (qGreen(v) > 120 && qGreen(v) > qRed(v) + 50 && qGreen(v) > qBlue(v) + 50)
					++green;
			}
		const double share = 100.0 * green / ((out.width() / 2) * (out.height() / 2));
		printf("incrustation : %.2f %% de pixels encore verts\n", share);
		if (share > 1.0)
			++bad;
	}
	printf(bad ? "ÉCHEC\n" : "OK\n");
	return bad ? 1 : 0;
}

// Amplitude of one frequency in a stereo block (Goertzel on the left channel).
static double toneAmp(const float *buf, int frames, double hz)
{
	const double w = 2 * M_PI * hz / 48000.0, k = 2 * std::cos(w);
	double s1 = 0, s2 = 0;
	for (int i = 0; i < frames; ++i) {
		const double s0 = buf[i * 2] + k * s1 - s2;
		s2 = s1, s1 = s0;
	}
	return 2 * std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - k * s1 * s2)) / frames;
}

int runSoundTest(const QString &dir, const QStringList &files)
{
	if (files.size() < 2) {
		printf("il faut : voix.wav, musique.wav\n");
		return 1;
	}
	QDir().mkpath(dir);
	int bad = 0;
	Project p;
	p.fps = 30;
	p.setFormat("16:9", 720);
	const QString v = p.importMedia(files[0]), m = p.importMedia(files[1]);
	if (v.isEmpty() || m.isEmpty())
		return 1;
	p.addToTimeline(v, kA1, 0);
	p.addToTimeline(m, kA1 + 1, 0);
	// Ducking: the 2 kHz music tone during a phrase (0.2-1.3 s) and late in a pause (4.75 s).
	auto musicAt = [&](const Project &q, qint64 ms, int len) {
		AudioMix mx;
		std::vector<float> pre(4800 * 2), buf(len * 2);
		for (qint64 t = std::max<qint64>(0, ms - 1500); t < ms; t += 100)
			mx.mix(q, t, 4800, pre.data()); // settles the envelopes
		mx.mix(q, ms, len, buf.data());
		return toneAmp(buf.data(), len, 2000);
	};
	p.master.duck = false;
	const double plain = musicAt(p, 3200, 9600);
	p.master.duck = true;
	const double underVoice = musicAt(p, 3200, 9600), inPause = musicAt(p, 4750, 9600);
	printf("musique : sans ducking %.3f  sous la voix %.3f (%.1f dB)  dans les pauses %.3f\n", plain, underVoice,
	       20 * std::log10(underVoice / plain), inPause);
	if (underVoice > plain * 0.4 || inPause < plain * 0.6)
		++bad;
	// Noise reduction on the voice: hiss in the pauses.
	auto pauseLevel = [&](const Project &q) {
		AudioMix mx;
		std::vector<float> buf(4800 * 2);
		double s = 0;
		int n = 0;
		for (qint64 t = 0; t < 10000; t += 100) {
			mx.mix(q, t, 4800, buf.data());
			if (std::fmod(t / 1000.0, 2.5) > 1.7 && std::fmod(t / 1000.0, 2.5) < 2.4)
				for (int i = 0; i < 4800; ++i)
					s += double(buf[i * 2]) * buf[i * 2], ++n;
		}
		return std::sqrt(s / std::max(1, n));
	};
	Project voiceOnly = p;
	voiceOnly.mixer[kA1 + 1].mute = true;
	const double hissBefore = pauseLevel(voiceOnly);
	for (Clip &c : voiceOnly.clips)
		if (c.track == kA1)
			c.fx.denoise = 0.7;
	const double hissAfter = pauseLevel(voiceOnly);
	printf("souffle dans les pauses : %.1f dB → %.1f dB\n", 20 * std::log10(hissBefore), 20 * std::log10(hissAfter));
	if (hissAfter > hissBefore * 0.35)
		++bad;
	// Loudness: export at -14 LUFS, then measure the file.
	const double before = measureLoudness(p);
	ExportSettings s;
	s.path = dir + "/son_-14lufs.mp4";
	const ExportResult r = exportProject(p, s);
	Project q;
	q.fps = 30;
	q.setFormat("16:9", 720);
	const QString f = q.importMedia(s.path);
	q.addToTimeline(f, kA1, 0);
	for (Clip &c : q.clips)
		if (c.track == 0)
			c.muted = true;
	q.master.duck = false;
	const double after = f.isEmpty() ? -70 : measureLoudness(q);
	printf("volume du film : %.1f LUFS → export %.1f LUFS (cible %.0f)\n", before, after, p.master.target);
	if (!r.ok || std::abs(after - p.master.target) > 1.0)
		++bad;
	for (Clip &c : p.clips)
		if (c.track == kA1)
			c.fx.denoise = 0.6, c.fx.comp = 0.5, c.fx.rumble = true, c.fx.high = 2;
	p.mixer[kA1 + 1].gainDb = -4;
	p.mixer[kA1 + 1].fx.low = 3;
	p.save(dir + "/son.studiomontage");
	printf(bad ? "ÉCHEC\n" : "OK\n");
	return bad ? 1 : 0;
}

int runExportTest(const QString &dir, const QStringList &files)
{
	if (files.isEmpty())
		return 1;
	QDir().mkpath(dir);
	Project p;
	p.fps = 30;
	p.setFormat("16:9", 720);
	for (const QString &f : files) {
		const QString id = p.importMedia(f);
		if (!id.isEmpty())
			p.addToTimeline(id, p.mediaById(id)->kind == Media::Audio ? kA1 : 0);
	}
	const qint64 d = p.duration();
	p.reperes.push_back({0, "chapitre", "Accueil"});
	p.reperes.push_back({d / 3, "chapitre", "Le message"});
	p.reperes.push_back({d * 2 / 3, "chapitre", "La prière"});
	printf("chapitres YouTube :\n%s", qPrintable(youtubeChapters(p)));
	int bad = 0;
	for (const QString codec : {"h264", "h265", "prores"}) {
		ExportSettings s;
		s.codec = codec;
		s.path = QString("%1/test_%2.%3").arg(dir, codec, codecExtension(codec));
		const ExportResult r = exportProject(p, s);
		printf("%-7s %s  %s  %.1f s (%.1fx)  %lld Ko\n", qPrintable(codec), r.ok ? "ok" : qPrintable(r.error), qPrintable(r.encoder),
		       r.seconds, r.realtime, (long long)(QFileInfo(s.path).size() / 1024));
		bad += !r.ok;
	}
	printf(bad ? "ÉCHEC\n" : "OK\n");
	return bad ? 1 : 0;
}

int runDemo(const QString &dir, const QStringList &files, int shortSide, const QString &format)
{
	QDir().mkpath(dir);
	Project p;
	p.name = "Démo StudioSpace";
	p.fps = 30;
	p.setFormat(format, shortSide);
	QStringList videos, photos;
	for (const QString &f : files) {
		QString err;
		const QString id = p.importMedia(f, &err);
		if (id.isEmpty()) {
			printf("illisible : %s (%s)\n", qPrintable(f), qPrintable(err));
			continue;
		}
		(p.mediaById(id)->kind == Media::Image ? photos : videos) << id;
	}
	if (videos.isEmpty()) {
		printf("aucune vidéo\n");
		return 1;
	}

	// Intro on V1.
	Clip intro;
	intro.id = p.newId("c");
	intro.kind = "intro";
	intro.style = "titre_cinema";
	intro.text = "Les sentiers";
	intro.subtext = "Un film StudioSpace";
	intro.track = 0;
	intro.start = 0;
	intro.in = 0;
	intro.out = 3500;
	intro.animOut = "fondu";
	p.clips.push_back(intro);

	const QStringList looks = {"expedition", "terre_doree", "foret_profonde", "crepuscule", "epique", "savane"};
	const QStringList transitions = {"fondu_noir", "pousser_gauche", "iris", "brulure", "flash", "zoom_avant"};
	qint64 t = intro.out;
	for (int i = 0; i < videos.size(); ++i) {
		const QString id = p.addToTimeline(videos[i], 0, t);
		Clip *c = p.clipById(id);
		c->in = 500;
		c->out = 4500;
		for (Clip &o : p.clips)
			if (o.link == c->link && o.id != id) {
				o.in = c->in;
				o.out = c->out;
				o.volume = 0.8;
				o.fadeIn = 300;
				o.fadeOut = 300;
			}
		c = p.clipById(id);
		c->grade.look = looks[i % looks.size()];
		c->transition = transitions[i % transitions.size()];
		c->transitionMs = 900;
		if (i == 1)
			c->effects.push_back({"bandes_cinema", 1.0});
		if (i == 2) { // slow motion, smooth
			p.setSpeed(id, 0.5);
			c = p.clipById(id);
		}
		if (i == 3) { // power window: subject lit, surroundings darker
			c->window.shape = "ellipse";
			c->window.invert = true;
			c->window.exposure = -0.5;
			c->window.saturation = -0.2;
			c->window.feather = 0.6;
		}
		if (i == 4)
			c->effects.push_back({"fuite_lumiere", 0.7});
		t = c->end();
	}

	// Title over the second clip (V3).
	const Clip *second = nullptr;
	for (const Clip &c : p.clips)
		if (c.track == 0 && c.kind == "media" && (!second || c.start < second->start) && c.start > intro.out - 1)
			second = &c;
	if (second) {
		Clip title;
		title.id = p.newId("c");
		title.kind = "titre";
		title.style = "bandeau";
		title.text = "Jour 1 — Le col";
		title.subtext = "2 300 m d'altitude";
		title.track = 2;
		title.start = second->start + 600;
		title.in = 0;
		title.out = 3000;
		p.clips.push_back(title);
	}
	// A photo inset on V2, sliding in, slowly growing.
	if (!photos.isEmpty()) {
		const QString id = p.addToTimeline(photos[0], 1, intro.out + 4500);
		Clip *c = p.clipById(id);
		c->out = 3500;
		c->xf.scale = 0.32;
		c->xf.x = 0.28;
		c->xf.y = -0.22;
		c->xfEnd = c->xf;
		c->xfEnd.scale = 0.36;
		c->animated = true;
		c->animIn = "glisser_droite";
		c->animOut = "fondu";
		c->grade.look = "pellicule_voyage";
	}
	// Ending title.
	Clip end;
	end.id = p.newId("c");
	end.kind = "titre";
	end.style = "cinema";
	end.text = "Fin";
	end.subtext = "Réalisé avec StudioSpace";
	end.track = 0;
	end.start = t;
	end.in = 0;
	end.out = 3000;
	end.transition = "fondu_noir";
	end.transitionMs = 800;
	p.clips.push_back(end);
	p.subtitles.push_back({intro.out + 300, intro.out + 3000, "On est partis à l'aube, avant la chaleur."});
	p.burnSubtitles = true;

	p.save(dir + "/demo.studiomontage");

	if (qEnvironmentVariableIsSet("STUDIOSPACE_BENCH")) {
		const Clip *c0 = nullptr;
		for (const Clip &c : p.clips)
			if (c.kind == "media" && c.track == 0 && !c0)
				c0 = &c;
		Renderer rb;
		QElapsedTimer e;
		e.start();
		for (int i = 0; i < 60; ++i)
			rb.render(p, c0->start + 1000 + i * 33, p.width, p.height);
		printf("BENCH render plein %.1f ms/image\n", e.elapsed() / 60.0);
		Clip raw = *c0;
		raw.grade = Grade();
		e.restart();
		for (int i = 0; i < 60; ++i)
			rb.clipFrame(p, raw, c0->start + 1000 + i * 33, p.width, p.height, true);
		printf("BENCH decode seul %.1f ms/image\n", e.elapsed() / 60.0);
		QImage img = rb.clipFrame(p, raw, c0->start + 1000, p.width, p.height, true);
		e.restart();
		for (int i = 0; i < 20; ++i) {
			QImage k = img;
			k.detach();
			Grade g = c0->grade;
			g.finish = 0;
			Renderer::applyGrade(k, g);
		}
		printf("BENCH LUT seule %.1f ms/image\n", e.elapsed() / 20.0);
		e.restart();
		for (int i = 0; i < 20; ++i) {
			QImage k = img;
			k.detach();
			Renderer::applyGrade(k, c0->grade);
		}
		printf("BENCH LUT+finitions %.1f ms/image\n", e.elapsed() / 20.0);
		// Cost along the film, at full size, 8 frames per second of film.
		for (qint64 t = 0; t < p.duration(); t += 1000) {
			rb.render(p, t, p.width, p.height); // warm-up (decoder open, seek)
			e.restart();
			for (int i = 1; i <= 8; ++i)
				rb.render(p, t + i * 33, p.width, p.height);
			printf("BENCH %5lld ms : %.1f ms/image\n", t, e.elapsed() / 8.0);
		}
		return 0;
	}
	// Still frames of key moments.
	Renderer r;
	const int pw = p.width / 2, ph = p.height / 2;
	const qint64 dur = p.duration();
	int n = 0;
	for (qint64 ms = 0; ms < dur; ms += 1000) {
		QElapsedTimer e;
		e.start();
		r.render(p, ms, pw, ph).save(QString("%1/image_%2.jpg").arg(dir).arg(n++, 3, 10, QChar('0')), "JPG", 90);
		printf("image %lld ms rendue en %lld ms\n", ms, e.elapsed());
	}
	ExportSettings s;
	s.path = dir + QString("/demo_%1p.mp4").arg(shortSide);
	const ExportResult res = exportProject(p, s, [](double f) {
		static int last = -1;
		if (int(f * 10) != last) {
			last = int(f * 10);
			printf("export %d %%\n", last * 10);
			fflush(stdout);
		}
		return true;
	});
	printf("export %s : %s, encodeur %s, %.1f s pour %.1f s de film (%.2f× le temps réel)\n", res.ok ? "ok" : "ÉCHEC",
	       qPrintable(res.ok ? s.path : res.error), qPrintable(res.encoder), res.seconds, dur / 1000.0, res.realtime);
	return res.ok ? 0 : 1;
}

} // namespace edit

// --- Tests of the régie ↔ editor bridge -----------------------------------------------------
#include "editbridge.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace edit {

int runBridgeTest(const QString &dir, const QStringList &files)
{
	QDir().mkpath(dir);
	if (files.isEmpty()) {
		printf("--fond clip.mp4[,enregistrement.mkv]\n");
		return 1;
	}
	// 1. A moment fort made ready to post, in the four formats.
	PostOptions o;
	o.title = "Le chœur se lève";
	o.lines = {{300, 2600, "Levez-vous, on chante ensemble !"},
		   {2700, 5200, "Que toute la salle se joigne à nous."},
		   {5300, 8000, "Merci Seigneur pour ce moment."}};
	for (const QString &fmt : {QStringLiteral("9:16"), QStringLiteral("1:1"), QStringLiteral("4:5"), QStringLiteral("16:9")}) {
		o.format = fmt;
		QString err;
		const Project p = forPost(files[0], o, &err);
		if (p.clips.isEmpty()) {
			printf("forPost %s : %s\n", qPrintable(fmt), qPrintable(err));
			return 1;
		}
		Renderer r;
		const QString tag = QString(fmt).replace(':', '-');
		for (qint64 ms : {1500LL, 3400LL, 6000LL})
			r.render(p, ms, p.width, p.height).save(QString("%1/poster_%2_%3.jpg").arg(dir, tag).arg(ms), "JPG", 90);
		printf("poster %s : %d x %d, %lld ms, %d clips\n", qPrintable(fmt), p.width, p.height, p.duration(),
		       int(p.clips.size()));
		if (fmt == "9:16") {
			ExportSettings s;
			s.path = dir + "/poster_9-16.mp4";
			const ExportResult res = exportProject(p, s);
			printf("export 9:16 %s en %.1f s (%.2fx temps réel, %s) %s\n", res.ok ? "ok" : "ÉCHEC", res.seconds,
			       res.realtime, qPrintable(res.encoder), qPrintable(res.error));
		}
	}
	// 2. A recording with its markers and subtitles.
	const QString rec = files.size() > 1 ? files[1] : files[0];
	const QFileInfo fi(rec);
	const QString base = fi.absolutePath() + "/" + fi.completeBaseName();
	QJsonArray marks;
	marks.append(QJsonObject{{"kind", "chapitre"}, {"ms", 2000}, {"titre", "Accueil"}});
	marks.append(QJsonObject{{"kind", "couper"}, {"ms", 4000}});
	marks.append(QJsonObject{{"kind", "couper"}, {"ms", 6000}});
	marks.append(QJsonObject{{"kind", "moment"}, {"ms", 7000}});
	marks.append(QJsonObject{{"kind", "chapitre"}, {"ms", 15000}, {"titre", "Louange"}});
	QFile f(base + ".reperes.json");
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(QJsonObject{{"reperes", marks}}).toJson());
	f.close();
	QFile srt(base + ".srt");
	if (srt.open(QIODevice::WriteOnly))
		srt.write("1\n00:00:01,000 --> 00:00:03,500\nBienvenue à tous\n\n2\n00:00:04,500 --> 00:00:05,500\nPassage raté\n\n"
			  "3\n00:00:08,000 --> 00:00:10,000\nOn continue\n\n");
	srt.close();
	QString err;
	Project p = fromRecording(rec, &err);
	if (p.clips.isEmpty()) {
		printf("fromRecording : %s\n", qPrintable(err));
		return 1;
	}
	const qint64 before = p.duration();
	printf("enregistrement : %d x %d, %lld ms, %d repères, %d sous-titres\n", p.width, p.height, before,
	       int(p.reperes.size()), int(p.subtitles.size()));
	printf("chapitres YouTube :\n%s\n", qPrintable(youtubeChapters(p.reperes, p.duration())));
	const int n = removeCutPassages(p);
	printf("passages retirés : %d, durée %lld -> %lld ms (attendu -2000)\n", n, before, p.duration());
	for (const Clip &c : p.clips)
		printf("  clip %s piste %d début %lld durée %lld\n", qPrintable(c.id), c.track, c.start, c.length());
	for (const Repere &r : p.reperes)
		printf("  repère %s %lld %s\n", qPrintable(r.kind), r.ms, qPrintable(r.title));
	for (const SubLine &s : p.subtitles)
		printf("  sous-titre %lld-%lld %s\n", s.a, s.b, qPrintable(s.text));
	p.save(dir + "/enregistrement.studiomontage");
	QFile::remove(base + ".reperes.json");
	QFile::remove(base + ".srt");
	return (n == 1 && before - p.duration() == 2000) ? 0 : 2;
}

} // namespace edit
