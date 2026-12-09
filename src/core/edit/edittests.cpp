// Checks of the editing operations, without files or window:
// studiospace --montage-unitaire
#include <cmath>
#include "edittrack.h"
#include "editaudio.h"
#include "editexport.h"
#include <cmath>
#include "editrender.h"
#include <QSet>
#include <QJsonArray>
#include "editproject.h"
#include "editai.h"
#include <QPainter>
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
		check(on(p, kA1, 3000)->in == 1000, "roll : le son suit");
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
		check(on(p, kA1, 2500) && on(p, kA1, 2500)->mediaId == "m0", "insérer : avec son son");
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
		Clip *s = const_cast<Clip *>(on(p, kA1, 1000));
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
	{
		// Tracks: old projects (A1 = 3) are read right; as many tracks as needed.
		Project p = twoClips();
		QJsonObject o = p.toJson();
		o.remove("pistes");
		QJsonArray cs = o["clips"].toArray();
		for (int i = 0; i < cs.size(); ++i) {
			QJsonObject c = cs[i].toObject();
			if (c["piste"].toInt() == kA1)
				c["piste"] = 3;
			cs[i] = c;
		}
		o["clips"] = cs;
		const Project old = Project::fromJson(o);
		check(on(old, kA1, 1000) && !on(old, 3, 1000), "pistes : ancien projet, le son reste sur A1");
		check(p.addTrack(false) && p.videoTracks == 4 && p.addTrack(true) && p.audioTracks == 4, "pistes : ajout V4 et A4");
		p.placeEdit("m0", 0, 1000, 5, 0, false);
		p.fitTracks();
		check(p.videoTracks == 6 && on(p, 5, 500) && on(p, kA1 + 5, 500), "pistes : un clip sur V6 et son son sur A6");
		check(!p.removeLastTrack(false), "pistes : on ne retire pas une piste pleine");
	}
	{
		// Several timelines, nesting.
		Project p = twoClips();
		const QString main = p.timelineId;
		const QString copy = p.addTimeline("Version 9:16", true);
		check(p.timelineList().size() == 2 && p.timelineDuration(copy) == 8000, "timelines : copie");
		QSet<QString> ids;
		for (const Clip &c : p.clips)
			ids << c.id;
		bool unique = true;
		for (const Clip &c : p.timelines[0].clips)
			unique &= !ids.contains(c.id);
		check(unique, "timelines : identifiants de clips uniques");
		p.openTimeline(copy);
		p.remove(on(p, 0, 1000)->id, true);
		check(p.duration() == 4000 && p.timelineDuration(main) == 8000, "timelines : chacune garde son montage");
		p.openTimeline(main);
		check(p.timelineId == main && p.duration() == 8000, "timelines : retour à la principale");

		const QString nested = p.nest(1000, 5000, "Passage");
		check(!nested.isEmpty() && p.duration() == 8000, "imbriquer : durée inchangée");
		const Clip *n = on(p, 0, 2000);
		check(n && n->kind == "sequence" && n->start == 1000 && n->length() == 4000 && on(p, kA1, 2000)
			      && on(p, kA1, 2000)->kind == "sequence",
		      "imbriquer : un clip ⧉ sur V1 et son son sur A1");
		check(on(p, 0, 500) && on(p, 0, 500)->kind == "media" && on(p, 0, 6000)->kind == "media", "imbriquer : le reste ne bouge pas");
		const Project inner = p.withTimeline(nested);
		const Clip *i0 = on(inner, 0, 1500);
		check(inner.duration() == 4000 && i0 && i0->mediaId == "m0" && i0->in == 2000, "imbriquer : le passage est dans la timeline imbriquée");
		p.openTimeline(nested);
		check(p.wouldLoop(main) && p.addSequence(main, 1, 0).isEmpty(), "imbriquer : pas de boucle");
		p.openTimeline(main);
		check(!p.removeTimeline(nested), "imbriquer : on ne supprime pas une timeline utilisée");
		const Project q = Project::fromJson(p.toJson());
		check(q.timelineList().size() == 3 && q.timelineDuration(nested) == 4000 && on(q, 0, 2000)->sequence == nested,
		      "timelines : enregistrées dans le projet");
	}
	{
		// Colour: curves, qualifier, tracking, shot match.
		const QVector<QPointF> sCurve{QPointF(0.25, 0.2), QPointF(0.75, 0.81)};
		check(std::abs(curveAt({}, 0.3) - 0.3) < 1e-9 && std::abs(curveAt(sCurve, 0.25) - 0.2) < 1e-6
			      && std::abs(curveAt(sCurve, 0.75) - 0.81) < 1e-6,
		      "courbes : passent par les points");
		bool mono = true;
		for (int i = 1; i <= 100; ++i)
			mono &= curveAt(sCurve, i / 100.0) >= curveAt(sCurve, (i - 1) / 100.0) - 1e-9;
		check(mono && curveAt(sCurve, 0) < 0.02 && curveAt(sCurve, 1) > 0.98, "courbes : régulières, de 0 à 1");
		Qualifier q;
		q.on = true;
		q.hue = 25;
		check(q.maskAt(25, 0.5, 0.5) > 0.99 && q.maskAt(200, 0.5, 0.5) < 0.01 && q.maskAt(25, 0.02, 0.5) < 0.01, "qualificateur : prend la peau, pas le ciel ni le gris");
		check(q.maskAt(355, 0.5, 0.5) > 0.5, "qualificateur : la teinte fait le tour (355° proche de 25°)");
		Window w;
		w.shape = "ellipse";
		w.track = {{0, 0.2, 0.5}, {1000, 0.6, 0.3}};
		check(std::abs(w.at(500).cx - 0.4) < 1e-9 && std::abs(w.at(500).cy - 0.4) < 1e-9 && std::abs(w.at(3000).cx - 0.6) < 1e-9,
		      "suivi : la forme suit les positions");
		// A textured frame and the same frame shifted by (7, -4).
		QImage f(200, 120, QImage::Format_Grayscale8);
		// Smooth "value noise", like a real picture (no repeating pattern).
		auto hash = [](int x, int y) { return double((x * 73856093 ^ y * 19349663) % 1000 + 1000) / 2000.0; };
		for (int y = 0; y < 120; ++y)
			for (int x = 0; x < 200; ++x) {
				const int gx = x / 8, gy = y / 8;
				const double fx = (x % 8) / 8.0, fy = (y % 8) / 8.0;
				const double v = (hash(gx, gy) * (1 - fx) + hash(gx + 1, gy) * fx) * (1 - fy)
						 + (hash(gx, gy + 1) * (1 - fx) + hash(gx + 1, gy + 1) * fx) * fy;
				f.scanLine(y)[x] = uchar(std::clamp(v, 0.0, 1.0) * 255);
			}
		const QImage patch = f.copy(QRect(80, 50, 32, 32));
		QImage g(200, 120, QImage::Format_Grayscale8);
		g.fill(0);
		for (int y = 0; y < 120; ++y)
			for (int x = 0; x < 200; ++x) {
				const int sx = x - 7, sy = y + 4;
				if (sx >= 0 && sy >= 0 && sx < 200 && sy < 120)
					g.scanLine(y)[x] = f.constScanLine(sy)[sx];
			}
		const QPoint fp = findPatch(g, patch, QPoint(80, 50), 16);
		if (fp != QPoint(87, 46))
			std::printf("  trouvé %d,%d\n", fp.x(), fp.y());
		check(fp == QPoint(87, 46), "suivi : retrouve le motif déplacé");
		QImage a(64, 36, QImage::Format_RGB32), b(64, 36, QImage::Format_RGB32);
		for (int y = 0; y < 36; ++y)
			for (int x = 0; x < 64; ++x) {
				const int v = (x * 4) % 200;
				a.setPixel(x, y, qRgb(v / 2 + 20, v / 2 + 20, v / 2 + 40)); // dull and blue
				b.setPixel(x, y, qRgb(v + 40, v + 30, v + 20));             // brighter and warm
			}
		double gn[3], lf[3];
		matchShot(a, b, gn, lf);
		const Renderer::Stats sb = Renderer::stats(b);
		const double mr = (Renderer::stats(a).mean[0]) * gn[0] + lf[0];
		check(std::abs(mr - sb.mean[0]) < 0.01 && gn[0] > 1.5, "égaliser : même lumière que la référence");
		Project p = twoClips();
		Clip *c = const_cast<Clip *>(on(p, 0, 1000));
		c->grade.curves[0] = sCurve;
		c->qualifier = q;
		c->window = w;
		const Project r = Project::fromJson(p.toJson());
		const Clip *rc = on(r, 0, 1000);
		check(rc->grade.curves[0].size() == 2 && rc->qualifier.on && rc->window.track.size() == 2 && !rc->grade.isNeutral(),
		      "couleur : courbes, qualificateur et suivi enregistrés");
	}
	{
		// Item 11: chroma key and stabilisation.
		QImage img(40, 10, QImage::Format_RGB32);
		for (int x = 0; x < 40; ++x)
			for (int y = 0; y < 10; ++y)
				img.setPixel(x, y, x < 10 ? qRgb(0, 177, 64)      // the screen
						   : x < 20 ? qRgb(0, 90, 32)     // the screen in shadow
						   : x < 30 ? qRgb(200, 150, 120) // skin
							    : qRgb(128, 128, 128)); // grey
		ChromaKey k;
		k.on = true;
		const QImage m = Renderer::keyMatte(img, k);
		check(m.constScanLine(5)[5] < 10 && m.constScanLine(5)[15] < 10, "incrustation : le fond vert part, même dans l'ombre");
		check(m.constScanLine(5)[25] > 245 && m.constScanLine(5)[35] > 245, "incrustation : la peau et le gris restent");
		QVector<Stabilize::Point> mo;
		for (int i = 0; i < 90; ++i)
			mo.push_back({qint64(i * 33), 0.002 + ((i % 2) ? 0.01 : -0.01), 0, 0}); // slow pan + shake
		const QVector<Stabilize::Point> sp = stabilizePath(mo, 0.6);
		double px = 0, worst = 0;
		for (int i = 1; i + 1 < 89; ++i) {
			px += mo[i].dx;
			const double here = px + sp[i].dx, next = px + mo[i + 1].dx + sp[i + 1].dx;
			worst = std::max(worst, std::abs(next - here - 0.002));
		}
		check(worst < 0.004 && sp.size() == mo.size(), "stabilisation : le tremblement est corrigé, le panoramique reste");
		Project p = twoClips();
		Clip *c = const_cast<Clip *>(on(p, 0, 1000));
		c->key = k;
		c->key.color = "#0047bb";
		c->stab.on = true;
		c->stab.motion = mo;
		c->stab.path = sp;
		const Project r = Project::fromJson(p.toJson());
		const Clip *rc = on(r, 0, 1000);
		check(rc->key.on && rc->key.color == "#0047bb" && rc->stab.on && rc->stab.path.size() == 90,
		      "incrustation et stabilisation enregistrées");
	}
	{
		// Item 12: sound processing and loudness.
		const int n = 48000;
		auto sine = [n](double hz, double amp) {
			std::vector<float> b(n * 2);
			for (int i = 0; i < n; ++i)
				b[i * 2] = b[i * 2 + 1] = float(amp * std::sin(2 * M_PI * hz * i / 48000.0));
			return b;
		};
		auto rms = [](const std::vector<float> &b, int from, int to) {
			double s = 0;
			for (int i = from; i < to; ++i)
				s += double(b[i * 2]) * b[i * 2];
			return std::sqrt(s / std::max(1, to - from));
		};
		LoudnessMeter lm;
		std::vector<float> t1k = sine(1000, 0.1);
		lm.add(t1k.data(), n);
		lm.add(t1k.data(), n);
		check(std::abs(lm.integrated() + 20) < 0.5, "LUFS : un 1 kHz à -20 dB mesure -20 LUFS");
		AudioFx eq;
		eq.low = 6;
		std::vector<float> lo = sine(60, 0.1), hi = sine(5000, 0.1);
		FxChain f1, f2;
		f1.process(eq, lo.data(), n);
		f2.process(eq, hi.data(), n);
		check(rms(lo, n / 2, n) > 0.07 * 1.8 && std::abs(rms(hi, n / 2, n) - 0.0707) < 0.01, "égaliseur : les graves montent, les aigus ne bougent pas");
		AudioFx cp;
		cp.comp = 0.7;
		std::vector<float> loud = sine(300, 0.9), soft = sine(300, 0.05);
		FxChain f3, f4;
		f3.process(cp, loud.data(), n);
		f4.process(cp, soft.data(), n);
		const double before = 0.9 / 0.05, after = rms(loud, n / 2, n) / rms(soft, n / 2, n);
		check(after < before / 3, "compresseur : l'écart entre fort et faible se resserre");
		// Noise reduction: noise alone, then noise under a "voice".
		std::vector<float> nz(n * 2);
		uint32_t seed = 7;
		for (int i = 0; i < n; ++i) {
			seed = seed * 1664525u + 1013904223u;
			const float v = (float(seed >> 8) / 16777216.f - 0.5f) * 0.02f;
			const float voice = i > n / 2 ? float(0.3 * std::sin(2 * M_PI * 220 * i / 48000.0)) : 0.f;
			nz[i * 2] = nz[i * 2 + 1] = v + voice;
		}
		AudioFx dn;
		dn.denoise = 0.8;
		FxChain f5;
		std::vector<float> nzIn = nz;
		f5.process(dn, nz.data(), n);
		check(rms(nz, n / 4, n / 2 - 100) < rms(nzIn, n / 4, n / 2 - 100) * 0.3 && rms(nz, n * 3 / 4, n) > rms(nzIn, n * 3 / 4, n) * 0.9,
		      "débruitage : le souffle seul baisse, la voix reste");
		Project p = twoClips();
		Clip *c = const_cast<Clip *>(on(p, kA1, 1000));
		if (c)
			c->fx = dn;
		p.mixer[kA1 + 1].gainDb = -6;
		p.mixer[kA1 + 1].role = "musique";
		p.master.target = -16;
		const Project r = Project::fromJson(p.toJson());
		check(r.mixer.value(kA1 + 1).gainDb == -6 && r.trackRole(kA1 + 1) == "musique" && r.trackRole(kA1) == "voix" &&
			      r.master.target == -16 && (!c || on(r, kA1, 1000)->fx.denoise == 0.8),
		      "mixeur : réglages des pistes et du master enregistrés");
	}
	{
		// Item 13: YouTube chapters.
		Project p = twoClips();
		p.reperes = {{4000, "chapitre", "Accueil"}, {9000, "chapitre", "Trop proche"}, {30000, "chapitre", "Message"}, {60000, "chapitre", ""}};
		const QString yt = youtubeChapters(p);
		check(yt == "00:00 Accueil\n00:30 Message\n01:00 Chapitre 3\n", "chapitres YouTube : 0:00 d'abord, 10 s d'écart, titres");
		p.reperes = {{0, "chapitre", "A"}, {20000, "chapitre", "B"}};
		check(youtubeChapters(p).isEmpty(), "chapitres YouTube : rien sous 3 chapitres");
		check(encoderCandidates("h265", false).first() == "libx265" && encoderCandidates("prores").first() == "prores_ks" &&
			      codecExtension("prores") == "mov",
		      "export : encodeurs H.265 et ProRes");
	}
	{
		// Lot 3, 14: cutting passages closes the gaps on every track.
		Project p = twoClips();
		p.subtitles = {{500, 1500, "avant", {}}, {2500, 2800, "dedans", {}}, {5000, 6000, "après", {}}};
		p.reperes = {{7000, "moment", "Fin"}};
		const qint64 before = p.duration();
		const qint64 gone = removeRanges(p, {{2000, 3000, "silence"}, {6000, 6500, "silence"}});
		bool noGap = true;
		for (int t : {0, int(kA1)}) {
			const QVector<int> idx = p.clipsOnTrack(t);
			for (int i = 1; i < idx.size(); ++i)
				noGap &= std::abs(p.clips[idx[i]].start - p.clips[idx[i - 1]].end()) <= 1;
		}
		check(gone == 1500 && p.duration() == before - 1500 && noGap, "silences : 1,5 s coupée, plus de trou sur V1 et A1");
		const Clip *v = on(p, 0, 2100), *a = on(p, kA1, 2100);
		check(v && a && v->sourceAt(2100) > 3000 && std::abs(v->sourceAt(2100) - a->sourceAt(2100)) < 2,
		      "silences : après la coupe, image et son restent synchronisés");
		check(p.subtitles.size() == 2 && p.subtitles[1].a == 4000 && p.reperes[0].ms == 5500,
		      "silences : sous-titres et repères suivent la coupe");
	}
	{
		// Lot 3, 15: words on the timeline, cutting words.
		Project p = twoClips();
		// Media m0 is heard from 1000 on the clip [0, 4000).
		p.transcripts["m0"] = {{1200, 1500, "Bonjour"}, {1600, 1900, "euh"}, {2100, 2500, "à"}, {2600, 3100, "tous"},
				       {9000, 9500, "hors-clip"}};
		QVector<TimelineWord> ws = timelineWords(p);
		check(ws.size() == 4 && ws[0].a == 200 && ws[3].text == "tous", "texte : les mots du média tombent au bon endroit de la timeline");
		check(isFiller("Euh,") && isFiller("hum") && !isFiller("Euhpheus") && !isFiller("tous"), "texte : « euh » reconnu, les vrais mots non");
		const QVector<Range> fr = findFillers(p);
		check(fr.size() == 1 && fr[0].a >= 500 && fr[0].b <= 1100, "texte : le « euh » est trouvé entre ses voisins");
		const QVector<Range> r = rangesForWords(ws, 1, 2); // "euh à"
		const qint64 before = p.duration();
		removeRanges(p, r);
		ws = timelineWords(p);
		QStringList left;
		for (const TimelineWord &w : ws)
			left << w.text;
		check(left.join(' ') == "Bonjour tous" && p.duration() < before, "texte : effacer « euh à » coupe le film, il reste « Bonjour tous »");
		const QVector<Word> lw = wordsFromLines({{0, 1000, "un deux trois", {}}});
		check(lw.size() == 3 && lw[0].a == 0 && lw[2].b <= 1000 && lw[1].a > lw[0].b - 1, "texte : une ligne de .srt partagée en mots");
		const Project j = Project::fromJson(p.toJson());
		check(j.transcripts.value("m0").size() == 5, "texte : la transcription est enregistrée dans le projet");
	}
	{
		// Lot 3, 16: subtitles from words, word timings kept.
		QVector<TimelineWord> ws;
		const QStringList t = QString("Dieu est bon. Tout le temps, et tout le temps Dieu est bon nous chantons ensemble ce matin").split(' ');
		for (int i = 0; i < t.size(); ++i)
			ws.push_back({qint64(i * 400), qint64(i * 400 + 320), t[i], "c", "m", i});
		const QVector<SubLine> subs = subtitlesFromWords(ws, 24, 3000);
		bool ok = !subs.isEmpty() && subs[0].text == "Dieu est bon.";
		for (const SubLine &s : subs)
			ok &= s.text.size() <= 24 && !s.words.isEmpty() && s.words.first().a == s.a && s.b > s.a;
		check(ok, "sous-titres animés : lignes courtes, coupées à la ponctuation, timings des mots");
		Project p;
		p.subtitles = subs;
		p.subtitleStyle = "pop";
		check(Project::fromJson(p.toJson()).subtitles[0].words.size() == 3, "sous-titres animés : les mots sont enregistrés");
	}
	{
		// Lot 3, 17: search without accents, several words, markers.
		Project p = twoClips();
		p.transcripts["m0"] = {{1200, 1500, "Bienvenue"}, {1600, 1900, "à"}, {2000, 2500, "l'Église"}, {2600, 3000, "ce"}, {3100, 3500, "matin"}};
		p.reperes = {{5000, "moment", "Louange"}};
		QVector<SearchHit> h = search(p, "eglise");
		check(h.size() == 1 && h[0].kind == "parole" && h[0].ms == 1000, "recherche : « eglise » trouve « l'Église » au bon moment");
		h = search(p, "ce matin");
		check(h.size() == 1 && h[0].endMs == 2500, "recherche : plusieurs mots qui se suivent");
		check(search(p, "louange").value(0).kind == "repere" && search(p, "rien du tout").isEmpty(), "recherche : repères, et rien quand rien");
	}
	{
		// Lot 3, 19: the subject is found across the picture.
		QImage img(320, 180, QImage::Format_RGB32);
		img.fill(QColor(40, 60, 90));
		QPainter pa(&img);
		pa.setBrush(QColor(196, 140, 110)); // a face
		pa.setPen(Qt::NoPen);
		pa.drawEllipse(QPointF(240, 60), 22, 28);
		pa.setBrush(QColor(120, 82, 60));   // a darker face elsewhere is found too
		pa.end();
		const double x = subjectX(img);
		QImage dark(320, 180, QImage::Format_RGB32);
		dark.fill(QColor(30, 30, 30));
		QPainter pd(&dark);
		pd.setBrush(QColor(110, 70, 50));
		pd.setPen(Qt::NoPen);
		pd.drawEllipse(QPointF(70, 70), 22, 28);
		pd.end();
		const double x2 = subjectX(dark);
		check(std::abs(x - 0.75) < 0.05 && std::abs(x2 - 0.22) < 0.05, "9:16 : le visage est trouvé (peau claire ou foncée)");
	}
	std::printf("%s : %d échec(s)\n", g_fail ? "ÉCHEC" : "TOUT EST BON", g_fail);
	return g_fail ? 1 : 0;
}

} // namespace edit
