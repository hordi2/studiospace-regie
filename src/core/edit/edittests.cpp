// Checks of the editing operations, without files or window:
// studiospace --montage-unitaire
#include <cmath>
#include "editproject.h"
#include <cstdio>

namespace edit {

static int g_fail = 0;
static void check(bool ok, const char *what)
{
	std::printf("%s  %s\n", ok ? "ok   " : "ÉCHEC", what);
	if (!ok)
		++g_fail;
}

// Two clips of 10 s media on V1+A1: [0, 4000) from media 1000-5000, [4000, 8000) from 2000-6000.
static Project twoClips()
{
	Project p;
	for (int k = 0; k < 2; ++k) {
		Media m;
		m.id = QString("m%1").arg(k);
		m.path = QString("/x/%1.mp4").arg(k);
		m.durationMs = 10000;
		m.hasAudio = true;
		p.media.push_back(m);
	}
	const QString a = p.placeEdit("m0", 1000, 5000, 0, 0, false);
	const QString b = p.placeEdit("m1", 2000, 6000, 0, 4000, false);
	(void)a;
	(void)b;
	return p;
}

static const Clip *on(const Project &p, int track, qint64 ms)
{
	for (const Clip &c : p.clips)
		if (c.track == track && ms >= c.start && ms < c.end())
			return &c;
	return nullptr;
}

int runEditTests()
{
	{
		Project p = twoClips();
		check(p.clips.size() == 4, "3 points : deux clips avec leur son");
		const QString b = on(p, 0, 5000)->id;
		check(p.roll(b, 3000), "roll : la coupe recule");
		check(on(p, 0, 2999)->end() == 3000 && on(p, 0, 3000)->in == 1000, "roll : 1er clip finit à 3 s, 2e commence 1 s plus tôt dans son média");
		check(on(p, 3, 3000)->in == 1000, "roll : le son suit");
		check(p.duration() == 8000, "roll : durée inchangée");
	}
	{
		Project p = twoClips();
		const QString a = on(p, 0, 0)->id;
		check(p.ripple(a, false, 3000), "ripple fin : raccourcir le 1er clip");
		check(on(p, 0, 3000)->start == 3000 && p.duration() == 7000, "ripple : la suite recule, pas de trou");
		check(p.ripple(a, true, 500), "ripple début");
		check(on(p, 0, 0)->in == 1500 && on(p, 0, 0)->start == 0 && p.duration() == 6500, "ripple début : reste à 0, suite recule");
	}
	{
		Project p = twoClips();
		const QString a = on(p, 0, 0)->id;
		check(p.slip(a, 700), "slip");
		check(on(p, 0, 0)->in == 1700 && on(p, 0, 0)->out == 5700 && on(p, 0, 0)->start == 0, "slip : même place, autre moment");
		check(!p.slip(a, 0), "slip nul");
		p.slip(a, -99999);
		check(on(p, 0, 0)->in == 0, "slip : s'arrête au début du média");
	}
	{
		Project p = twoClips();
		// Third clip, then slide the middle one.
		p.placeEdit("m0", 0, 3000, 0, 8000, false);
		const QString mid = on(p, 0, 5000)->id;
		check(p.slide(mid, 1000), "slide");
		const Clip *m = p.clipById(mid);
		check(m->start == 5000 && on(p, 0, 4999)->end() == 5000 && on(p, 0, 9000)->start == 9000, "slide : voisins ajustés");
		check(p.duration() == 11000, "slide : durée inchangée");
	}
	{
		Project p = twoClips();
		p.placeEdit("m0", 0, 2000, 0, 2000, true);
		check(p.duration() == 10000 && on(p, 0, 2500)->mediaId == "m0" && on(p, 0, 2500)->in == 0, "insérer : la suite avance de 2 s");
		check(on(p, 3, 2500) && on(p, 3, 2500)->mediaId == "m0", "insérer : avec son son");
		Project q = twoClips();
		q.placeEdit("m1", 0, 2000, 0, 3000, false);
		check(q.duration() == 8000 && on(q, 0, 3500)->mediaId == "m1" && on(q, 0, 5500)->start == 5000, "écraser : remplace 3-5 s");
	}
	{
		Project p = twoClips();
		check(p.snapPoint(3950, 100) == 4000 && p.snapPoint(3800, 100) == 3800, "magnétisme");
	}
	{
		// Key frames: interpolation, curves, sound, cut.
		Project p = twoClips();
		Clip *c = const_cast<Clip *>(on(p, 0, 1000));
		Keyframe a;
		a.t = 0;
		a.xf.scale = 1;
		a.ease = "lineaire";
		Keyframe b;
		b.t = 2000;
		b.xf.scale = 2;
		b.xf.x = 0.5;
		c->setKey(b);
		c->setKey(a);
		check(c->keys.size() == 2 && c->keys[0].t == 0, "clés : triées");
		check(std::abs(c->transformAt(1000).scale - 1.5) < 1e-6 && std::abs(c->transformAt(1000).x - 0.25) < 1e-6, "clés : linéaire au milieu");
		check(std::abs(c->transformAt(3000).scale - 2) < 1e-6, "clés : après la dernière, on garde sa valeur");
		c->keys[0].ease = "doux";
		check(c->transformAt(500).scale < 1.125 && std::abs(c->transformAt(1000).scale - 1.5) < 1e-6, "clés : courbe douce (lent au départ)");
		c->keys[0].ease = "rebond";
		check(c->transformAt(1800).scale > 2.0, "clés : le rebond dépasse un peu");
		check(c->volumeAt(1000) == c->volume, "clés image : le son ne change pas");
		Keyframe v1;
		v1.t = 1000;
		v1.volume = 1.0;
		v1.ease = "lineaire";
		Keyframe v2;
		v2.t = 3000;
		v2.volume = 0.2;
		Clip *s = const_cast<Clip *>(on(p, 3, 1000));
		s->setKey(v1);
		s->setKey(v2);
		check(std::abs(s->volumeAt(2000) - 0.6) < 1e-6 && std::abs(s->volumeAt(0) - 1.0) < 1e-6, "clés de volume");
		c->keys[0].ease = "lineaire";
		const QString id = c->id;
		p.split(id, 1000);
		const Clip *l = p.clipById(id), *r = on(p, 0, 1500);
		check(l->keys.size() == 2 && r->keys.size() == 2 && r->keys[0].t == 0 && std::abs(r->transformAt(0).scale - 1.5) < 1e-6
			      && std::abs(r->transformAt(1000).scale - 2) < 1e-6,
		      "coupe : chaque côté garde ses clés");
		Project q = Project::fromJson(p.toJson());
		check(q.clipById(id) && q.clipById(id)->keys.size() == 2 && q.clipById(id)->keys[0].ease == "lineaire", "clés : enregistrées dans le projet");
	}
	std::printf("%s : %d échec(s)\n", g_fail ? "ÉCHEC" : "TOUT EST BON", g_fail);
	return g_fail ? 1 : 0;
}

} // namespace edit
