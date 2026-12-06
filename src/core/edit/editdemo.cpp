#include "editdemo.h"
#include "editexport.h"
#include "editproject.h"
#include "editrender.h"
#include <QDir>
#include <QElapsedTimer>
#include <cstdio>

namespace edit {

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
