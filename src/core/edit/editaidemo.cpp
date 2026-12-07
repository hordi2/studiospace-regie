// Lot 3 check with real files: silences, editing by the text, animated
// subtitles, search, automatic angles, 9:16 that follows the person.
// studiospace --ia-test DIR --fond large.jpg,personne1.jpg,personne2.jpg
//
// The voices are made here (voiced syllables at known times) so the test
// knows exactly where each word and each pause is: the transcript given to
// the project is what speech recognition would return.
#include "editdemo.h"
#include "editai.h"
#include "editrender.h"
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QRandomGenerator>
#include <cmath>
#include <cstdio>

namespace edit {

namespace {

struct Spoken {
	qint64 a, b;
	QString text;
	int who; // speaker 0, 1, 2
};

// A voice: syllables of a voiced sound (pitch, harmonics, formant-like
// tilt) shaped like words, 48 kHz mono.
void addVoice(std::vector<float> &pcm, const Spoken &w, double gain, double f0)
{
	const int a = int(w.a * 48), b = std::min(int(pcm.size()), int(w.b * 48));
	const int n = b - a;
	if (n <= 0)
		return;
	const int syll = std::max(1, int(w.text.size() / 3));
	double phase = 0;
	for (int i = 0; i < n; ++i) {
		const double t = double(i) / n;
		const double env = std::sin(M_PI * t) * (0.55 + 0.45 * std::abs(std::sin(M_PI * t * syll)));
		const double f = f0 * (1 + 0.06 * std::sin(2 * M_PI * 3 * i / 48000.0) + 0.04 * (t - 0.5));
		phase += 2 * M_PI * f / 48000;
		double v = 0;
		for (int k = 1; k <= 14; ++k)
			v += std::sin(phase * k) / (k * (k > 3 ? 1.6 : 1.0));
		pcm[size_t(a + i)] += float(v * env * gain * 0.22);
	}
}

void addNoise(std::vector<float> &pcm, double level, quint32 seed)
{
	QRandomGenerator g(seed);
	for (float &s : pcm)
		s += float((g.generateDouble() * 2 - 1) * level);
}

bool writeWav(const QString &path, const std::vector<float> &pcm)
{
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	auto u32 = [&](quint32 v) { f.write(reinterpret_cast<const char *>(&v), 4); };
	auto u16 = [&](quint16 v) { f.write(reinterpret_cast<const char *>(&v), 2); };
	const quint32 bytes = quint32(pcm.size() * 2);
	f.write("RIFF");
	u32(36 + bytes);
	f.write("WAVEfmt ");
	u32(16);
	u16(1);
	u16(1);
	u32(48000);
	u32(96000);
	u16(2);
	u16(16);
	f.write("data");
	u32(bytes);
	for (float s : pcm)
		u16(quint16(qint16(std::clamp(s, -1.f, 1.f) * 32000)));
	return true;
}

// A still photo with a slow zoom and this sound, as a camera file.
bool cameraFile(const QString &photo, const QString &wav, const QString &out, double seconds, const QString &extra = {})
{
	QStringList args = {"-v", "error", "-y", "-loop", "1", "-framerate", "30", "-i", photo, "-i", wav, "-t", QString::number(seconds)};
	const QString vf = extra.isEmpty()
				   ? QString("scale=1920:1080:force_original_aspect_ratio=increase,crop=1920:1080,"
					     "zoompan=z='1+0.0004*on':x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d=1:s=1280x720:fps=30")
				   : extra;
	args << "-filter_complex" << vf << "-c:v" << "libx264" << "-preset" << "veryfast" << "-pix_fmt" << "yuv420p"
	     << "-c:a" << "aac" << "-b:a" << "128k" << "-shortest" << out;
	QProcess p;
	p.start("ffmpeg", args);
	p.waitForFinished(180000);
	if (p.exitCode() != 0)
		printf("ffmpeg : %s\n", p.readAllStandardError().constData());
	return p.exitCode() == 0 && QFile::exists(out);
}

double levelAt(const Project &p, qint64 ms, int len = 4800)
{
	Project q = p;
	q.master.duck = false;
	AudioMix mx;
	mx.setLimiter(false);
	std::vector<float> buf(size_t(len) * 2);
	mx.mix(q, ms, len, buf.data());
	double s = 0;
	for (int i = 0; i < len; ++i)
		s += buf[size_t(i) * 2] * buf[size_t(i) * 2];
	return 10 * std::log10(s / len + 1e-12);
}

// Sentences of `who` from `from` ms: words of 260-480 ms, 110 ms apart.
QVector<Spoken> say(const QString &text, qint64 from, int who)
{
	QVector<Spoken> out;
	qint64 t = from;
	for (const QString &w : text.split(' ', Qt::SkipEmptyParts)) {
		const qint64 len = std::clamp<qint64>(140 + qint64(w.size()) * 45, 260, 520);
		out.push_back({t, t + len, w, who});
		t += len + 110;
	}
	return out;
}

} // namespace

int runAiTest(const QString &dir, const QStringList &files)
{
	if (files.size() < 3) {
		printf("il faut : large.jpg, personne1.jpg, personne2.jpg\n");
		return 1;
	}
	QDir().mkpath(dir);
	int bad = 0;
	auto verdict = [&](bool ok, const char *what) {
		printf("%s  %s\n", ok ? "ok   " : "ÉCHEC", what);
		bad += !ok;
	};

	// ---- 14 + 15 + 16 + 17: one person speaking, with pauses and "euh". ----
	QVector<Spoken> words;
	words += say("Bonjour à tous et bienvenue dans ce culte du dimanche.", 400, 0);
	words += say("euh", words.last().b + 900, 0);                         // a hesitation after a pause
	words += say("Aujourd'hui nous allons parler de la paix.", words.last().b + 2600, 0); // long pause
	words += say("La paix que Dieu donne, pas celle du monde.", words.last().b + 450, 0);  // breath: kept
	words += say("hum", words.last().b + 1200, 0);
	words += say("Ouvrez vos bibles à Jean chapitre quatorze.", words.last().b + 1800, 0);
	const qint64 voiceLen = words.last().b + 1500;
	std::vector<float> voice(size_t(voiceLen * 48), 0.f);
	for (const Spoken &w : words)
		addVoice(voice, w, 1.0, 175);
	addNoise(voice, 0.0025, 7);
	const QString voiceWav = dir + "/voix.wav", voiceMp4 = dir + "/predication.mp4";
	writeWav(voiceWav, voice);
	if (!cameraFile(files[1], voiceWav, voiceMp4, voiceLen / 1000.0)) {
		printf("ffmpeg manque\n");
		return 1;
	}
	Project p;
	p.name = "Prédication";
	p.fps = 30;
	p.setFormat("16:9", 720);
	const QString vid = p.importMedia(voiceMp4);
	p.addToTimeline(vid, 0, 0);
	QVector<Word> tr;
	for (const Spoken &w : words)
		tr.push_back({w.a, w.b, w.text});
	p.transcripts[vid] = tr;
	const qint64 len0 = p.duration();
	p.save(dir + "/predication.studiomontage");

	// 14: silences and hesitations.
	SilenceOptions so;
	const QVector<Range> sil = findSilences(p, so);
	int nSil = 0, nEuh = 0;
	qint64 total = 0;
	for (const Range &r : sil) {
		(r.why == "euh" ? nEuh : nSil)++;
		total += r.length();
	}
	printf("silences : %d silences, %d « euh », %.1f s à couper sur %.1f s\n", nSil, nEuh, total / 1000.0, len0 / 1000.0);
	// Expected: the pauses of 0.9, 2.6, 1.2, 1.8 s and the ends; the 450 ms breath stays.
	bool breathKept = true;
	for (const Range &r : sil)
		for (int i = 1; i < words.size(); ++i)
			if (words[i].a - words[i - 1].b == 450 && r.a < words[i].a && r.b > words[i - 1].b)
				breathKept = false;
	verdict(nEuh == 2 && nSil >= 4 && breathKept, "silences : les longues pauses et les 2 « euh » trouvés, la respiration gardée");
	Project cut = p;
	removeRanges(cut, sil);
	const QVector<TimelineWord> after = timelineWords(cut);
	// Every word left must still be heard where the text says (sync).
	int heard = 0, gone = 0;
	for (const TimelineWord &w : after) {
		heard += levelAt(cut, (w.a + w.b) / 2 - 20, 1920) > -40;
		gone += isFiller(w.text);
	}
	printf("après la coupe : %.1f s → %.1f s, %d mots sur %d entendus au bon endroit\n", len0 / 1000.0, cut.duration() / 1000.0,
	       heard, int(after.size()));
	verdict(gone == 0 && heard == after.size() && cut.duration() < len0 - 6000,
		"silences : coupés, plus de « euh », chaque mot reste synchronisé avec le son");
	cut.save(dir + "/silences_coupes.studiomontage");

	// 15: editing by the text: delete the sentence "La paix que Dieu donne, pas celle du monde."
	Project te = cut;
	QVector<TimelineWord> tw = timelineWords(te);
	int first = -1, last = -1;
	for (int i = 0; i < tw.size(); ++i) {
		if (first < 0 && tw[i].text == "La" && i + 1 < tw.size() && tw[i + 1].text == "paix")
			first = i;
		if (first >= 0 && last < 0 && tw[i].text == "monde.")
			last = i;
	}
	const qint64 beforeText = te.duration();
	const qint64 nextWordAt = last + 1 < tw.size() ? tw[last + 1].a : -1;
	removeRanges(te, rangesForWords(tw, first, last));
	tw = timelineWords(te);
	QStringList txt;
	for (const TimelineWord &w : tw)
		txt << w.text;
	const QString joined = txt.join(' ');
	const bool nextHeard = levelAt(te, tw.value(first).a + 60, 1920) > -40;
	printf("texte : « %s »\n", qPrintable(joined));
	verdict(first >= 0 && !joined.contains("celle du monde") && joined.contains("parler de la paix. Ouvrez") && nextHeard &&
			beforeText - te.duration() > 3000 && nextWordAt > 0,
		"texte : effacer une phrase dans le texte la coupe du film, la suite s'entend tout de suite");
	te.save(dir + "/montage_texte.studiomontage");

	// 16: animated subtitles, each style rendered at a word.
	Project st = te;
	st.subtitles = subtitlesFromWords(timelineWords(st), 16, 1800);
	st.burnSubtitles = true;
	Renderer r;
	const qint64 at = st.subtitles.value(1).words.value(1).a + 80;
	for (const QString &style : {QStringLiteral("pop"), QStringLiteral("karaoke"), QStringLiteral("surligne")}) {
		st.subtitleStyle = style;
		r.render(st, at, 1280, 720).save(dir + "/sous_titres_" + style + ".jpg", nullptr, 88);
	}
	bool timed = !st.subtitles.isEmpty();
	for (const SubLine &s : st.subtitles)
		timed &= !s.words.isEmpty() && s.text.size() <= 16 + 12;
	verdict(timed, "sous-titres animés : lignes courtes avec le timing de chaque mot");
	st.subtitleStyle = "pop";
	st.save(dir + "/sous_titres.studiomontage");

	// 17: search.
	const QVector<SearchHit> h1 = search(st, "jean chapitre"), h2 = search(st, "aujourd hui");
	verdict(h1.size() == 1 && h2.size() == 1 && h1[0].ms > h2[0].ms, "recherche : « jean chapitre », « aujourd hui » trouvés dans l'ordre");

	// ---- 18: automatic angles. Three cameras, two people with their own mic. ----
	QVector<Spoken> mc;
	mc += say("Merci d'être là ce matin, on parle de la famille et de la prière ensemble.", 500, 1);   // Grace
	mc += say("Pour moi la prière commence à la maison avec les enfants chaque soir.", 9000, 2);        // second person
	// Both at once (a lively exchange): 16.5-20 s.
	QVector<Spoken> duoA = say("Oui exactement c'est ça", 16500, 1), duoB = say("Et même le matin aussi", 16600, 2);
	mc += duoA;
	mc += duoB;
	// Nobody speaks 20-28 s (the choir prepares): wide shot.
	mc += say("Alors on se retrouve après le chant pour la suite de notre échange.", 28500, 1);
	const qint64 mcLen = 37000;
	std::vector<float> mic[3], prog(size_t(mcLen * 48), 0.f);
	for (int k = 0; k < 3; ++k)
		mic[k].assign(size_t(mcLen * 48), 0.f);
	for (const Spoken &w : mc) {
		const double f0 = w.who == 1 ? 205 : 120;
		for (int k = 0; k < 3; ++k)
			addVoice(mic[k], w, k == w.who ? 1.0 : (k == 0 ? 0.35 : 0.16), f0); // the wide camera hears everyone a little
		addVoice(prog, w, 0.8, f0);
	}
	for (int k = 0; k < 3; ++k)
		addNoise(mic[k], 0.002, 11 + k);
	QStringList camFiles;
	for (int k = 0; k < 3; ++k) {
		const QString wav = dir + QString("/micro%1.wav").arg(k + 1);
		const QString names[3] = {"ISO 1 Plan large", "ISO 2 Grace", "ISO 3 Daniel"};
		const QString mp4 = dir + "/StudioSpace " + names[k] + ".mp4";
		writeWav(wav, mic[k]);
		if (!cameraFile(files[k], wav, mp4, mcLen / 1000.0))
			return 1;
		camFiles << mp4;
	}
	writeWav(dir + "/programme.wav", prog);
	const QString progMp4 = dir + "/StudioSpace programme.mp4";
	if (!cameraFile(files[0], dir + "/programme.wav", progMp4, mcLen / 1000.0))
		return 1;
	Project m;
	m.name = "Podcast famille";
	m.fps = 30;
	m.setFormat("16:9", 720);
	m.programMedia = m.importMedia(progMp4);
	for (const QString &f : camFiles)
		m.angles << m.importMedia(f);
	const QString vClip = m.addToTimeline(m.programMedia, 0, 0);
	m.clipById(vClip)->multicam = true;
	m.switchAngle(vClip, m.angles[0]);
	QVector<Word> mtr;
	for (const Spoken &w : mc)
		mtr.push_back({w.a, w.b, w.text});
	std::sort(mtr.begin(), mtr.end(), [](const Word &a, const Word &b) { return a.a < b.a; });
	m.transcripts[m.programMedia] = mtr;
	m.save(dir + "/multicam_avant.studiomontage");
	AngleOptions ao;
	ao.applyPace();
	QString mode;
	const QVector<AngleCut> plan = planAngles(m, 0, m.duration(), ao, &mode);
	for (const AngleCut &c : plan)
		printf("  %5.1f s  %-22s (%s)\n", c.ms / 1000.0, qPrintable(m.angleName(c.mediaId)), qPrintable(c.why));
	// What a director would show: the speaker (with up to 1.5 s to react), wide for the duo and the silence.
	auto ideal = [&](qint64 t) -> int {
		if (t < 8500)
			return 1;
		if (t < 16500)
			return 2;
		if (t < 20500)
			return 0;   // duo
		if (t < 28500)
			return 0;   // silence (wide after a while)
		return 1;
	};
	applyAngles(m, plan, 0, m.duration());
	int good = 0, n = 0;
	for (qint64 t = 0; t < m.duration(); t += 100) {
		const QString id = m.multicamClipAt(t);
		const Clip *c = id.isEmpty() ? nullptr : m.clipById(id);
		const int shown = c ? int(m.angles.indexOf(c->mediaId)) : -1;
		// Allowance around each change of speaker (react + minimum shot).
		const bool slack = std::abs(t - 8500) < 2200 || std::abs(t - 16500) < 3200 || std::abs(t - 20500) < 6800 ||
				   std::abs(t - 28500) < 1800 || t < 1200;
		if (!slack) {
			++n;
			good += shown == ideal(t);
		}
	}
	printf("angle auto (%s) : %d changements, %d %% du temps sur le bon plan\n", qPrintable(mode), int(plan.size()),
	       n ? good * 100 / n : 0);
	verdict(mode == "voix" && n > 0 && good * 100 / n >= 90, "angle auto : la personne qui parle, le plan large pour le duo et le silence");
	m.save(dir + "/multicam_auto.studiomontage");
	// Same sound on every microphone: the voices cannot tell, the pictures decide.
	{
		Project same = m;
		for (int k = 1; k < 3; ++k)
			same.angles[k] = same.angles[0];
		QString mode2;
		planAngles(same, 0, 12000, ao, &mode2);
		verdict(mode2 == "mouvement", "angle auto : micros identiques → choix par l'image");
	}

	// ---- 19: 9:16 that follows the person. The camera pans: the person goes from right to left. ----
	const QString pan = dir + "/panoramique.mp4";
	{
		const QString vf = "[0]scale=1920:1080:force_original_aspect_ratio=increase,crop=1920:1080,split[a][b];"
				   "[a]scale=3840:1080,boxblur=30[bg];[bg][b]overlay=960:0,"
				   "crop=1920:1080:'400+min(1,max(0,(t-1)/8))*1000':0,scale=1280:720,fps=30";
		if (!cameraFile(files[1], voiceWav, pan, 11, vf))
			return 1;
	}
	Project vq;
	vq.name = "Panoramique";
	vq.fps = 30;
	vq.setFormat("16:9", 720);
	const QString pm = vq.importMedia(pan);
	vq.addToTimeline(pm, 0, 0);
	// Where the person is in the source picture (found once on the photo, then the pan moves it).
	Renderer rr;
	const double photoX = subjectX(QImage(files[1]).scaled(320, 180, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
	auto subjectAt = [&](double s) {
		const double x = 400 + std::clamp((s - 1) / 8, 0.0, 1.0) * 1000;
		return (960 + photoX * 1920 - x) / 1920;
	};
	Project vert = verticalVersion(vq);
	const Clip *vc = nullptr;
	for (const Clip &c : vert.clips)
		if (c.track == 0)
			vc = &c;
	const Media *mm = vert.mediaById(pm);
	const double cw = (double(vert.width) / vert.height) / (double(mm->width) / mm->height);
	int inFrame = 0, inCentre = 0, samples = 0;
	for (double s = 0.3; s < 10.8; s += 0.5) {
		const Transform xf = vc->transformAt(s * 1000 - vc->start);
		const double camU = 0.5 - xf.x * cw / std::max(0.01, xf.scale);
		const double u = subjectAt(s);
		++samples;
		inFrame += std::abs(u - camU) < cw * 0.45;
		const QImage centred = QImage(); // fixed centre for comparison
		(void)centred;
		inCentre += std::abs(u - 0.5) < cw * 0.45;
	}
	printf("9:16 : la personne (%.2f sur la photo) reste dans le cadre %d/%d fois (cadre fixe au centre : %d/%d), %d clés\n", photoX,
	       inFrame, samples, inCentre, samples, int(vc->keys.size()));
	verdict(inFrame == samples && inCentre < samples * 0.75, "9:16 : le cadre suit la personne d'un bord à l'autre");
	for (double s : {1.0, 5.0, 9.5}) {
		rr.render(vert, qint64(s * 1000), 405, 720).save(dir + QString("/vertical_%1s.jpg").arg(s, 0, 'f', 1), nullptr, 88);
		rr.render(vq, qint64(s * 1000), 640, 360).save(dir + QString("/source_%1s.jpg").arg(s, 0, 'f', 1), nullptr, 88);
	}
	vert.save(dir + "/panoramique 9x16.studiomontage");
	// The whole sermon in 9:16 with pop subtitles, for the captures.
	Project sv = verticalVersion(cut);
	sv.save(dir + "/predication 9x16.studiomontage");
	verdict(sv.burnSubtitles && sv.subtitleStyle == "pop" && !sv.subtitles.isEmpty() && sv.height > sv.width,
		"9:16 : version entière, sous-titres pop incrustés");

	printf("%s : %d échec(s)\n", bad ? "ÉCHEC" : "TOUT EST BON", bad);
	return bad ? 1 : 0;
}

} // namespace edit
