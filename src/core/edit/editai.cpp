#include "editai.h"
#include "editrender.h"
#include "mediareader.h"
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

namespace edit {

// --- Ranges ---------------------------------------------------------------------------

QVector<Range> mergeRanges(QVector<Range> r, qint64 gapMs)
{
	std::sort(r.begin(), r.end(), [](const Range &x, const Range &y) { return x.a < y.a; });
	QVector<Range> out;
	for (const Range &x : r) {
		if (x.b <= x.a)
			continue;
		if (!out.isEmpty() && x.a <= out.last().b + gapMs) {
			out.last().b = std::max(out.last().b, x.b);
			if (out.last().why != x.why && !x.why.isEmpty())
				out.last().why = out.last().why.isEmpty() ? x.why : out.last().why;
		} else {
			out.push_back(x);
		}
	}
	return out;
}

// Trims the head of a clip so it starts at `at` (timeline), keeping the rest in place.
static void trimHead(Clip &c, qint64 at)
{
	const qint64 cut = at - c.start;
	if (cut <= 0)
		return;
	const qint64 src = qint64(std::llround(cut * c.speed));
	if (c.reverse)
		c.out -= src;
	else
		c.in += src;
	c.start = at;
	c.transition.clear();
	c.transitionMs = 0;
	for (Keyframe &k : c.keys)
		k.t -= cut;
	c.keys.erase(std::remove_if(c.keys.begin(), c.keys.end(), [](const Keyframe &k) { return k.t < 0; }), c.keys.end());
}

static void trimTail(Clip &c, qint64 at)
{
	const qint64 cut = c.end() - at;
	if (cut <= 0)
		return;
	const qint64 src = qint64(std::llround(cut * c.speed));
	if (c.reverse)
		c.in += src;
	else
		c.out -= src;
}

qint64 removeRanges(Project &p, QVector<Range> ranges)
{
	ranges = mergeRanges(ranges);
	qint64 removed = 0;
	const qint64 tol = 12;
	// From the last to the first, so the earlier times stay true.
	for (int ri = int(ranges.size()) - 1; ri >= 0; --ri) {
		const qint64 a = std::max<qint64>(0, ranges[ri].a), b = ranges[ri].b;
		if (b - a < 20)
			continue;
		// Cut the clips that cross an edge (their linked sound follows).
		for (const qint64 edge : {a, b}) {
			QStringList crossing;
			for (const Clip &c : std::as_const(p.clips))
				if (c.start + tol < edge && c.end() - tol > edge)
					crossing << c.id;
			for (const QString &id : crossing) {
				const Clip *c = p.clipById(id);
				if (c && c->start + tol < edge && c->end() - tol > edge)
					p.split(id, edge);
			}
		}
		const qint64 len = b - a;
		for (int i = int(p.clips.size()) - 1; i >= 0; --i) {
			Clip &c = p.clips[i];
			if (c.start >= a - tol && c.end() <= b + tol) {
				p.clips.removeAt(i); // inside the passage
				continue;
			}
			if (c.start < b && c.end() > a) { // a sliver left by the tolerance
				if (c.start >= a)
					trimHead(c, b);
				else
					trimTail(c, a);
			}
		}
		for (Clip &c : p.clips)
			if (c.start >= b - tol)
				c.start = std::max(a, c.start - len);
		// Subtitles: inside goes, across is trimmed, after moves back.
		QVector<SubLine> subs;
		for (SubLine s : std::as_const(p.subtitles)) {
			auto shift = [&](qint64 t) { return t >= b ? t - len : (t > a ? a : t); };
			if (s.a >= a && s.b <= b)
				continue;
			QVector<Word> ws;
			for (Word w : std::as_const(s.words)) {
				if (w.a >= a && w.b <= b)
					continue;
				w.a = shift(w.a);
				w.b = shift(w.b);
				if (w.b > w.a)
					ws.push_back(w);
			}
			if (!s.words.isEmpty()) {
				if (ws.isEmpty())
					continue;
				QStringList t;
				for (const Word &w : std::as_const(ws))
					t << w.text;
				s.text = t.join(' ');
			}
			s.words = ws;
			s.a = shift(s.a);
			s.b = shift(s.b);
			if (s.b - s.a >= 200)
				subs.push_back(s);
		}
		p.subtitles = subs;
		for (Repere &r : p.reperes)
			r.ms = r.ms >= b ? r.ms - len : (r.ms > a ? a : r.ms);
		removed += len;
	}
	return removed;
}

// --- Silences -------------------------------------------------------------------------

bool isFiller(const QString &word)
{
	static const QStringList fillers = {"euh", "heu", "euhh", "euhm", "hum", "hmm", "hm", "mmh", "mm", "bah",
					    "ben", "beh", "uh", "um", "uhm", "erm", "eh", "ah"};
	const QString f = foldText(word).remove(' ');
	return fillers.contains(f);
}

QVector<Range> findSilences(const Project &src, const SilenceOptions &o, const std::function<bool(double)> &progress)
{
	QVector<Range> out;
	Project p = src;
	// Voices only: music and effects tracks are muted for the measure.
	for (int t = kA1; t < kA1 + kMaxTracks; ++t) {
		const QString role = p.trackRole(t);
		if (role == "musique" || role == "effets") {
			TrackMix m = p.trackMix(t);
			m.mute = true;
			p.mixer[t] = m;
		}
	}
	p.master.duck = false;
	p.master.gainDb = 0;
	const qint64 len = p.duration();
	if (len <= 0)
		return out;
	AudioMix mix;
	mix.setLimiter(false);
	const int stepMs = 20, frames = 48 * stepMs;
	std::vector<float> buf(size_t(frames) * 2);
	QVector<float> db;
	db.reserve(int(len / stepMs) + 1);
	for (qint64 t = 0; t < len; t += stepMs) {
		mix.mix(p, t, frames, buf.data());
		double s = 0;
		for (int i = 0; i < frames; ++i) {
			const double m = 0.5 * (buf[size_t(i) * 2] + buf[size_t(i) * 2 + 1]);
			s += m * m;
		}
		db.push_back(float(10 * std::log10(s / frames + 1e-12)));
		if (progress && (db.size() % 250) == 0 && !progress(double(t) / len))
			return {};
	}
	// A noisy room: the threshold rises above its floor (but stays under the voices).
	QVector<float> sorted = db;
	std::sort(sorted.begin(), sorted.end());
	const float floor = sorted[int(sorted.size() * 0.1)];
	const float median = sorted[int(sorted.size() * 0.5)];
	double thr = std::max(o.thresholdDb, double(floor) + 8);
	thr = std::min(thr, double(median) - 6);
	thr = std::max(thr, o.thresholdDb); // never below what was asked
	int runStart = -1;
	auto close = [&](int endIdx) {
		const qint64 a0 = qint64(runStart) * stepMs, b0 = std::min(len, qint64(endIdx) * stepMs);
		if (b0 - a0 < o.minMs)
			return;
		const qint64 a = a0 == 0 ? 0 : a0 + o.keepMs;
		const qint64 b = b0 >= len ? len : b0 - o.keepMs;
		if (b - a >= 100)
			out.push_back({a, b, "silence"});
	};
	for (int i = 0; i < db.size(); ++i) {
		const bool quiet = db[i] < thr;
		if (quiet && runStart < 0)
			runStart = i;
		else if (!quiet && runStart >= 0) {
			close(i);
			runStart = -1;
		}
	}
	if (runStart >= 0)
		close(int(db.size()));
	if (o.fillers)
		out += findFillers(src);
	if (progress)
		progress(1);
	return mergeRanges(out);
}

QVector<Range> findFillers(const Project &p)
{
	QVector<Range> out;
	const QVector<TimelineWord> ws = timelineWords(p);
	for (int i = 0; i < ws.size(); ++i) {
		if (!isFiller(ws[i].text))
			continue;
		const qint64 prevEnd = i > 0 ? ws[i - 1].b : 0;
		const qint64 nextStart = i + 1 < ws.size() ? ws[i + 1].a : ws[i].b + 400;
		const qint64 a = std::max(prevEnd + 40, ws[i].a - 60);
		const qint64 b = std::min(nextStart - 40, ws[i].b + 60);
		if (b - a >= 80)
			out.push_back({a, b, "euh"});
	}
	return out;
}

// --- Transcript -----------------------------------------------------------------------

QString foldText(const QString &s)
{
	const QString d = s.normalized(QString::NormalizationForm_D);
	QString out;
	out.reserve(d.size());
	for (const QChar ch : d) {
		if (ch.category() == QChar::Mark_NonSpacing)
			continue;
		if (ch.isLetterOrNumber())
			out += ch.toLower();
		else
			out += ' ';
	}
	if (out.contains(QChar(0x0153)))
		out.replace(QChar(0x0153), "oe");
	return out.simplified();
}

QVector<TimelineWord> timelineWords(const Project &p)
{
	QVector<TimelineWord> out;
	bool audioHasWords = false;
	for (const Clip &c : p.clips)
		if (isAudioTrack(c.track) && c.kind == "media" && !p.transcripts.value(c.mediaId).isEmpty())
			audioHasWords = true;
	for (const Clip &c : p.clips) {
		if (c.kind != "media" || c.reverse)
			continue;
		if (audioHasWords ? !isAudioTrack(c.track) : !isVideoTrack(c.track))
			continue;
		const auto it = p.transcripts.constFind(c.mediaId);
		if (it == p.transcripts.constEnd())
			continue;
		const QVector<Word> &ws = it.value();
		for (int i = 0; i < ws.size(); ++i) {
			const Word &w = ws[i];
			const qint64 wa = std::max(w.a, c.in), wb = std::min(w.b, c.out);
			if (wb - wa < std::max<qint64>(1, (w.b - w.a) / 2))
				continue; // mostly cut away
			TimelineWord t;
			t.a = c.start + qint64((wa - c.in) / c.speed);
			t.b = c.start + qint64((wb - c.in) / c.speed);
			t.text = w.text;
			t.clipId = c.id;
			t.mediaId = c.mediaId;
			t.index = i;
			out.push_back(t);
		}
	}
	std::sort(out.begin(), out.end(), [](const TimelineWord &x, const TimelineWord &y) { return x.a < y.a; });
	// Two microphones transcribed hear the same words: keep one.
	QVector<TimelineWord> uniq;
	for (const TimelineWord &w : std::as_const(out)) {
		bool dup = false;
		for (int k = int(uniq.size()) - 1; k >= 0 && uniq[k].b > w.a - 50; --k)
			if (std::abs(uniq[k].a - w.a) < 150 && foldText(uniq[k].text) == foldText(w.text)) {
				dup = true;
				break;
			}
		if (!dup)
			uniq.push_back(w);
	}
	return uniq;
}

QVector<Range> rangesForWords(const QVector<TimelineWord> &words, int first, int last)
{
	if (words.isEmpty())
		return {};
	first = std::clamp(first, 0, int(words.size()) - 1);
	last = std::clamp(last, first, int(words.size()) - 1);
	const qint64 a = first > 0 ? std::max(words[first - 1].b + 60, words[first].a - 200)
				   : std::max<qint64>(0, words[first].a - 200);
	const qint64 b = last + 1 < words.size() ? std::min(words[last + 1].a - 60, words[last].b + 200)
						 : words[last].b + 200;
	if (b <= a)
		return {};
	return {Range{a, b, "texte"}};
}

QVector<Word> wordsFromLines(const QVector<SubLine> &lines)
{
	QVector<Word> out;
	for (const SubLine &l : lines) {
		if (!l.words.isEmpty()) {
			out += l.words;
			continue;
		}
		const QStringList parts = l.text.simplified().split(' ', Qt::SkipEmptyParts);
		if (parts.isEmpty() || l.b <= l.a)
			continue;
		int total = 0;
		for (const QString &w : parts)
			total += int(w.size()) + 1;
		double t = double(l.a);
		const double per = double(l.b - l.a) / total;
		for (const QString &w : parts) {
			const double d = (w.size() + 1) * per;
			out.push_back({qint64(t), qint64(t + d * 0.92), w});
			t += d;
		}
	}
	return out;
}

void setTranscriptFromLines(Project &p, const QString &mediaId, const QVector<SubLine> &lines)
{
	p.transcripts[mediaId] = wordsFromLines(lines);
}

QVector<Word> transcribeMedia(const Media &m, const Recogniser &recognise, const std::function<bool(double)> &progress)
{
	QVector<Word> out;
	if (!recognise || !m.hasAudio)
		return out;
	AudioReader r;
	if (!r.open(m.path))
		return out;
	const qint64 len = m.durationMs;
	const qint64 pieceMs = 25000;
	std::vector<float> st(size_t(48 * pieceMs) * 2);
	std::vector<float> mono;
	for (qint64 t = 0; t < len; t += pieceMs) {
		const qint64 n = std::min(pieceMs, len - t);
		const int frames = int(48 * n);
		r.read(double(t), frames, 1.0, false, st.data());
		// 48 kHz stereo → 16 kHz mono (average of three: enough for speech).
		mono.assign(size_t(frames / 3), 0.f);
		for (int i = 0; i < frames / 3; ++i) {
			float s = 0;
			for (int k = 0; k < 3; ++k)
				s += st[size_t(i * 3 + k) * 2] + st[size_t(i * 3 + k) * 2 + 1];
			mono[size_t(i)] = s / 6.f;
		}
		for (Word w : recognise(mono.data(), mono.size())) {
			w.a += t;
			w.b += t;
			out.push_back(w);
		}
		if (progress && !progress(double(t + n) / std::max<qint64>(1, len)))
			break;
	}
	return out;
}

// --- Animated subtitles ---------------------------------------------------------------

QVector<SubLine> subtitlesFromWords(const QVector<TimelineWord> &words, int maxChars, qint64 maxMs)
{
	QVector<SubLine> out;
	SubLine cur;
	int chars = 0;
	auto flush = [&] {
		if (cur.words.isEmpty())
			return;
		QStringList t;
		for (const Word &w : std::as_const(cur.words))
			t << w.text;
		cur.text = t.join(' ');
		cur.a = cur.words.first().a;
		cur.b = cur.words.last().b + 150;
		out.push_back(cur);
		cur = SubLine();
		chars = 0;
	};
	for (int i = 0; i < words.size(); ++i) {
		const TimelineWord &w = words[i];
		const QString text = w.text.trimmed();
		if (text.isEmpty())
			continue;
		if (!cur.words.isEmpty()) {
			const qint64 gap = w.a - cur.words.last().b;
			if (gap > 600 || chars + text.size() + 1 > maxChars || w.b - cur.words.first().a > maxMs)
				flush();
		}
		cur.words.push_back({w.a, w.b, text});
		chars += int(text.size()) + 1;
		const QChar end = text.back();
		if (end == '.' || end == '?' || end == '!' || (end == ',' && chars > maxChars / 2))
			flush();
	}
	flush();
	for (int i = 0; i + 1 < out.size(); ++i)
		out[i].b = std::min(out[i].b, out[i + 1].a);
	return out;
}

QVector<Named> subtitleStyles()
{
	return {{"bandeau", "Bandeau sombre"},
		{"contour", "Contour (sans fond)"},
		{"karaoke", "Karaoké : le mot dit s'allume"},
		{"pop", "Pop réseaux : 2-3 mots, gros, le mot dit grossit"},
		{"surligne", "Surligné : une pastille suit le mot dit"}};
}

bool animatedSubtitleStyle(const QString &id)
{
	return id == "karaoke" || id == "pop" || id == "surligne";
}

// --- Search ---------------------------------------------------------------------------

QVector<SearchHit> search(const Project &p, const QString &query, int maxHits)
{
	QVector<SearchHit> hits;
	const QString q = foldText(query);
	if (q.isEmpty())
		return hits;
	// What is said: the folded words joined, each character knowing its word.
	const QVector<TimelineWord> ws = timelineWords(p);
	QString joined = " ";
	QVector<int> owner = {-1};
	for (int i = 0; i < ws.size(); ++i) {
		const QString f = foldText(ws[i].text);
		if (f.isEmpty())
			continue;
		for (const QChar ch : f) {
			joined += ch;
			owner.push_back(i);
		}
		joined += ' ';
		owner.push_back(-1);
	}
	const QString needle = " " + q;
	for (qsizetype at = joined.indexOf(needle); at >= 0 && hits.size() < maxHits; at = joined.indexOf(needle, at + 1)) {
		const int first = owner.value(int(at) + 1, -1);
		const int last = owner.value(int(at + needle.size()) - 1, first);
		if (first < 0)
			continue;
		QStringList ctx;
		for (int k = std::max(0, first - 4); k <= std::min(int(ws.size()) - 1, last + 5); ++k)
			ctx << (k == first ? "«" : "") + ws[k].text + (k == last ? "»" : "");
		hits.push_back({ws[first].a, ws[std::max(first, last)].b, "parole", ctx.join(' ')});
	}
	auto contains = [&](const QString &s) { return (" " + foldText(s) + " ").contains(" " + q); };
	for (const Repere &r : p.reperes)
		if (contains(r.title) || contains(r.kind))
			hits.push_back({r.ms, r.ms, "repere", r.title.isEmpty() ? r.kind : r.title});
	for (const Clip &c : p.clips)
		if (c.kind != "media" && (contains(c.text) || contains(c.subtext)))
			hits.push_back({c.start, c.end(), "titre", (c.text + " " + c.subtext).simplified()});
	if (ws.isEmpty()) // without a transcript, the subtitles are what is said
		for (const SubLine &s : p.subtitles)
			if (contains(s.text))
				hits.push_back({s.a, s.b, "sous-titre", s.text});
	for (const Media &m : p.media)
		if (contains(QFileInfo(m.path).completeBaseName()))
			for (const Clip &c : p.clips)
				if (c.mediaId == m.id) {
					hits.push_back({c.start, c.end(), "media", QFileInfo(m.path).completeBaseName()});
					break;
				}
	std::stable_sort(hits.begin(), hits.end(), [](const SearchHit &a, const SearchHit &b) { return a.ms < b.ms; });
	if (hits.size() > maxHits)
		hits.resize(maxHits);
	return hits;
}

// --- Automatic angles -----------------------------------------------------------------

void AngleOptions::applyPace()
{
	if (pace == "calme") {
		minShotMs = 5000;
		reactMs = 1500;
		silenceMs = 9000;
		duoMs = 4000;
	} else if (pace == "vif") {
		minShotMs = 1800;
		reactMs = 500;
		silenceMs = 4000;
		duoMs = 1800;
	} else {
		minShotMs = 3000;
		reactMs = 900;
		silenceMs = 6000;
		duoMs = 2500;
	}
}

static QString wideOf(const Project &p, const AngleOptions &o)
{
	if (!o.wideAngle.isEmpty())
		return o.wideAngle;
	for (const QString &id : p.angles) {
		const QString n = foldText(p.angleName(id));
		if (n.contains("large") || n.contains("wide") || n.contains("general"))
			return id;
	}
	return p.angles.value(0);
}

QVector<AngleCut> planAngles(const Project &p, qint64 a, qint64 b, const AngleOptions &o, QString *mode,
			     const std::function<bool(double)> &progress)
{
	QVector<AngleCut> plan;
	const QStringList cams = p.angles;
	if (cams.size() < 2 || b <= a)
		return plan;
	const int K = int(cams.size());
	const int stepMs = 100;
	const int N = int((b - a) / stepMs);
	if (N <= 0)
		return plan;
	// Programme time of each step (through the multicam clip under it).
	QVector<double> prog(N, -1);
	for (int i = 0; i < N; ++i) {
		const qint64 t = a + qint64(i) * stepMs;
		const QString id = p.multicamClipAt(t);
		if (id.isEmpty())
			continue;
		const Clip *c = p.clipById(id);
		const Media *m = p.mediaById(c->mediaId);
		prog[i] = c->sourceAt(double(t)) + (m ? m->syncMs : 0);
	}
	// Level of each camera's microphone, 100 ms at a time.
	QVector<QVector<float>> lv(K, QVector<float>(N, -120.f));
	std::vector<float> buf(size_t(48 * stepMs) * 2);
	for (int k = 0; k < K; ++k) {
		const Media *m = p.mediaById(cams[k]);
		if (!m || !m->hasAudio)
			continue;
		AudioReader r;
		if (!r.open(m->path))
			continue;
		for (int i = 0; i < N; ++i) {
			if (prog[i] < 0)
				continue;
			const double t = prog[i] - m->syncMs;
			if (t < 0 || t >= m->durationMs)
				continue;
			r.read(t, 48 * stepMs, 1.0, false, buf.data());
			double s = 0;
			for (int f = 0; f < 48 * stepMs; ++f) {
				const double v = 0.5 * (buf[size_t(f) * 2] + buf[size_t(f) * 2 + 1]);
				s += v * v;
			}
			lv[k][i] = float(10 * std::log10(s / (48 * stepMs) + 1e-12));
			if (progress && (i % 200) == 0 && !progress(0.5 * (k + double(i) / N) / K))
				return {};
		}
	}
	// Smooth (300 ms) so syllables do not flicker.
	for (int k = 0; k < K; ++k) {
		QVector<float> s = lv[k];
		for (int i = 0; i < N; ++i) {
			float m = -120;
			for (int d = -1; d <= 1; ++d)
				m = std::max(m, lv[k][std::clamp(i + d, 0, N - 1)]);
			s[i] = m;
		}
		lv[k] = s;
	}
	// Do the microphones tell who speaks? (All the same sound = no.)
	double spread = 0;
	int voiced = 0;
	for (int i = 0; i < N; ++i) {
		QVector<float> col;
		for (int k = 0; k < K; ++k)
			col << lv[k][i];
		std::sort(col.begin(), col.end(), std::greater<float>());
		if (col[0] > o.thresholdDb) {
			spread += col[0] - col[1];
			++voiced;
		}
	}
	const bool byVoice = voiced > N / 20 && spread / std::max(1, voiced) > 4.0;
	// Else: who moves (mouths, hands) in each camera, 5 times a second.
	QVector<QVector<float>> mv(K, QVector<float>(N, 0.f));
	if (!byVoice) {
		for (int k = 0; k < K; ++k) {
			const Media *m = p.mediaById(cams[k]);
			if (!m || m->kind != Media::Video)
				continue;
			VideoReader r;
			if (!r.open(m->path))
				continue;
			QImage prev;
			float last = 0;
			for (int i = 0; i < N; ++i) {
				if (prog[i] < 0)
					continue;
				if (i % 2 == 0) {
					const double t = prog[i] - m->syncMs;
					if (t < 0 || t >= m->durationMs)
						continue;
					const QImage f = r.frameAt(t, 96, 54).convertToFormat(QImage::Format_Grayscale8);
					if (!prev.isNull() && f.size() == prev.size()) {
						double d = 0;
						for (int y = 8; y < 54; ++y) { // the lower part, where people are
							const uchar *a = f.constScanLine(y), *c = prev.constScanLine(y);
							for (int x = 12; x < 84; ++x)
								d += std::abs(int(a[x]) - int(c[x])) > 10 ? 1 : 0;
						}
						last = float(d);
					}
					prev = f;
				}
				mv[k][i] = last;
				if (progress && (i % 100) == 0 && !progress(0.5 + 0.5 * (k + double(i) / N) / K))
					return {};
			}
			// Each camera against its own calm (a busy background is not a speaker).
			QVector<float> s = mv[k];
			std::sort(s.begin(), s.end());
			const float base = std::max(1.f, s[int(s.size() * 0.3)]);
			for (float &v : mv[k])
				v /= base;
		}
	}
	if (mode)
		*mode = byVoice ? QStringLiteral("voix") : QStringLiteral("mouvement");
	const QString wide = wideOf(p, o);
	const int wideK = std::max(0, int(cams.indexOf(wide)));
	// The director's rules, step by step. A camera is "speaking" when its
	// level is above the threshold and close to the loudest (its own mic,
	// not the bleed); it stays speaking 800 ms after (pauses between words).
	auto value = [&](int k, int i) { return byVoice ? double(lv[k][i]) : double(mv[k][i]); };
	auto active = [&](int k, int i) {
		double top = -1e9;
		for (int j = 0; j < K; ++j)
			top = std::max(top, value(j, i));
		if (byVoice)
			return value(k, i) > o.thresholdDb && value(k, i) > top - 6;
		return value(k, i) > 1.8 && value(k, i) > top * 0.8;
	};
	QVector<qint64> activeUntil(K, -1);
	int cur = -1, cand = -1;
	qint64 curSince = 0, candSince = 0, lastVoice = a, duoSince = -1;
	for (int i = 0; i < N; ++i) {
		const qint64 t = a + qint64(i) * stepMs;
		if (prog[i] < 0)
			continue;
		int loud = -1;
		for (int k = 0; k < K; ++k)
			if (active(k, i)) {
				activeUntil[k] = t + 800;
				if (loud < 0 || value(k, i) > value(loud, i))
					loud = k;
			}
		QVector<int> speaking;
		for (int k = 0; k < K; ++k)
			if (k != wideK && activeUntil[k] >= t)
				speaking << k;
		if (!speaking.isEmpty() || (loud == wideK && activeUntil[wideK] >= t))
			lastVoice = t;
		// Two people (or more) at once: the wide shot after a moment.
		if (speaking.size() >= 2) {
			if (duoSince < 0)
				duoSince = t;
		} else {
			duoSince = -1;
		}
		int want = cur;
		QString why = byVoice ? "voix" : "mouvement";
		if (duoSince >= 0 && t - duoSince >= o.duoMs) {
			want = wideK;
			why = "large";
		} else if (speaking.size() == 1) {
			want = speaking[0];
		} else if (speaking.isEmpty() && t - lastVoice >= o.silenceMs) {
			want = wideK;
			why = "large";
		}
		if (cur < 0) { // the first shot: whoever speaks first (from the very start)
			if (want < 0 && t - a < o.silenceMs)
				continue;
			cur = want >= 0 ? want : wideK;
			curSince = t;
			plan.push_back({a, cams[cur], want >= 0 && why != "large" ? why : QStringLiteral("large")});
			continue;
		}
		if (want != cand) {
			cand = want;
			candSince = t;
		}
		const bool held = cand >= 0 && cand != cur && t - candSince >= (why == "large" ? 0 : o.reactMs);
		const bool tooLong = o.maxShotMs > 0 && cur != wideK && t - curSince >= o.maxShotMs;
		if ((held || tooLong) && t - curSince >= o.minShotMs) {
			cur = held ? cand : wideK;
			curSince = t;
			plan.push_back({t, cams[cur], held ? why : QStringLiteral("large")});
		}
	}
	if (progress)
		progress(1);
	return plan;
}

int applyAngles(Project &p, const QVector<AngleCut> &plan, qint64 a, qint64 b)
{
	int n = 0;
	for (int i = 0; i < plan.size(); ++i) {
		const AngleCut &c = plan[i];
		if (c.ms < a || c.ms >= b)
			continue;
		const QString before = p.multicamClipAt(c.ms);
		const Clip *cl = before.isEmpty() ? nullptr : p.clipById(before);
		if (!cl || cl->mediaId == c.mediaId)
			continue;
		if (!p.cutToAngle(c.ms, c.mediaId).isEmpty())
			++n;
	}
	return n;
}

// --- 9:16 that follows the person -----------------------------------------------------

double subjectX(const QImage &frameIn, const QImage &previous)
{
	if (frameIn.isNull())
		return -1;
	const QImage f = frameIn.convertToFormat(QImage::Format_RGB32);
	const QImage pv = previous.isNull() ? QImage() : previous.convertToFormat(QImage::Format_RGB32);
	const int W = f.width(), H = f.height();
	QVector<double> col(W, 0.0);
	double total = 0;
	for (int y = 1; y < H - 1; ++y) {
		// People's faces and bodies are in the upper two thirds.
		const double yw = y < H * 0.7 ? 1.0 : 0.4;
		const QRgb *row = reinterpret_cast<const QRgb *>(f.constScanLine(y));
		const QRgb *up = reinterpret_cast<const QRgb *>(f.constScanLine(y - 1));
		const QRgb *pr = pv.size() == f.size() ? reinterpret_cast<const QRgb *>(pv.constScanLine(y)) : nullptr;
		for (int x = 1; x < W - 1; ++x) {
			const int r = qRed(row[x]), g = qGreen(row[x]), bl = qBlue(row[x]);
			const double Y = 0.299 * r + 0.587 * g + 0.114 * bl;
			const double cb = 128 - 0.168736 * r - 0.331264 * g + 0.5 * bl;
			const double cr = 128 + 0.5 * r - 0.418688 * g - 0.081312 * bl;
			double w = 0;
			if (Y > 45 && cr > 136 && cr < 178 && cb > 80 && cb < 130 && r > g && r > bl)
				w += 3.0; // skin, any complexion (Cr band)
			const double gx = std::abs(qGray(row[x + 1]) - qGray(row[x - 1]));
			const double gy = std::abs(qGray(row[x]) - qGray(up[x]));
			w += std::min(1.0, (gx + gy) / 80.0) * 0.4; // detail
			if (pr && std::abs(qGray(row[x]) - qGray(pr[x])) > 18)
				w += 2.0; // motion
			col[x] += w * yw;
			total += w * yw;
		}
	}
	if (total < W * H * 0.02)
		return -1;
	// The densest band (about the width of the vertical frame).
	const int band = std::max(4, W / 4);
	double s = 0, best = -1;
	int bestX = W / 2;
	for (int x = 0; x < W; ++x) {
		s += col[x];
		if (x >= band)
			s -= col[x - band];
		if (x >= band - 1 && s > best) {
			best = s;
			bestX = x - band / 2;
		}
	}
	// Centre of mass inside that band (finer than the band step).
	double m = 0, mx = 0;
	for (int x = std::max(0, bestX - band / 2); x < std::min(W, bestX + band / 2); ++x) {
		m += col[x];
		mx += col[x] * x;
	}
	return m > 0 ? (mx / m + 0.5) / W : double(bestX) / W;
}

int autoReframe(Project &p, const std::function<bool(double)> &progress)
{
	const double canvasAspect = double(p.width) / std::max(1, p.height);
	QVector<int> todo;
	for (int i = 0; i < p.clips.size(); ++i) {
		const Clip &c = p.clips[i];
		if (c.track != 0 || c.kind != "media" || !c.keys.isEmpty())
			continue;
		const Media *m = p.mediaById(c.mediaId);
		if (!m || m->width <= 0 || m->height <= 0)
			continue;
		if (double(m->width) / m->height <= canvasAspect * 1.05)
			continue; // already fits
		todo << i;
	}
	Renderer r;
	int done = 0;
	for (int n = 0; n < todo.size(); ++n) {
		Clip &c = p.clips[todo[n]];
		const Media *m = p.mediaById(c.mediaId);
		const double cw = canvasAspect / (double(m->width) / m->height); // part of the width seen
		Clip raw = c;
		raw.grade = Grade();
		raw.window = Window();
		raw.qualifier = Qualifier();
		raw.key = ChromaKey();
		raw.effects.clear();
		raw.keys.clear();
		raw.xf = Transform();
		raw.animated = false;
		const int W = 192, H = std::max(32, int(std::lround(W * double(m->height) / m->width)));
		const qint64 len = c.length();
		const qint64 step = 200;
		QVector<double> xs;
		QImage prev;
		for (qint64 t = 0; t < len; t += step) {
			const QImage f = r.clipFrame(p, raw, c.start + t, W, H, false);
			xs << subjectX(f, prev);
			prev = f;
			if (progress && !progress((n + double(t) / len) / todo.size()))
				return done;
		}
		// Holes (nothing found) take the last place seen, else the middle.
		double lastSeen = -1;
		for (double &x : xs)
			if (x < 0)
				x = lastSeen;
			else
				lastSeen = x;
		for (int i = int(xs.size()) - 1, next = -1; i >= 0; --i) { // leading holes
			if (xs[i] >= 0)
				next = i;
			else
				xs[i] = next >= 0 ? xs[next] : 0.5;
		}
		// Median of 5 (one wrong picture does not move the camera).
		QVector<double> med = xs;
		for (int i = 0; i < xs.size(); ++i) {
			QVector<double> w;
			for (int d = -2; d <= 2; ++d)
				w << xs[std::clamp(i + d, 0, int(xs.size()) - 1)];
			std::sort(w.begin(), w.end());
			med[i] = w[2];
		}
		// The operator: still while the subject stays in the middle third of
		// the frame, a soft move (700 ms) when it leaves it.
		const double lo = cw / 2, hi = 1 - cw / 2;
		auto clampU = [&](double u) { return std::clamp(u, lo, hi); };
		const double scale = c.xf.scale > 0 ? c.xf.scale : 1;
		auto toX = [&](double u) { return (0.5 - u) * scale / cw; };
		double cam = clampU(med.value(0, 0.5));
		QVector<Keyframe> keys;
		Keyframe k0;
		k0.t = 0;
		k0.xf = c.xf;
		k0.xf.x = toX(cam);
		keys << k0;
		const qint64 moveMs = 700;
		qint64 busyUntil = 0;
		for (int i = 1; i < med.size(); ++i) {
			const qint64 t = qint64(i) * step;
			if (t < busyUntil)
				continue;
			const double target = clampU(med[i]);
			if (std::abs(target - cam) > cw * 0.17) {
				// Look a little ahead: go where the subject settles.
				double settle = target;
				for (int j = i; j < std::min(int(med.size()), i + 4); ++j)
					settle = 0.5 * settle + 0.5 * clampU(med[j]);
				Keyframe hold = k0;
				hold.t = t;
				hold.xf.x = toX(cam);
				Keyframe go = k0;
				go.t = std::min(len, t + moveMs);
				go.xf.x = toX(settle);
				if (keys.last().t < hold.t - 30)
					keys << hold;
				keys << go;
				cam = settle;
				busyUntil = go.t + 400;
			}
		}
		if (keys.size() == 1) {
			c.xf.x = k0.xf.x; // the subject never moves: one fixed frame
			c.xfEnd = c.xf;
		} else {
			c.keys = keys;
		}
		// The linked picture clips (same link) on V1 are handled on their own.
		++done;
	}
	if (progress)
		progress(1);
	return done;
}

Project verticalVersion(const Project &src, const std::function<bool(double)> &progress)
{
	Project q = src;
	q.timelines.clear(); // the open timeline only
	const int shortSide = std::clamp(std::min(src.width, src.height), 720, 1080);
	q.setFormat("9:16", shortSide);
	q.name = (src.name.isEmpty() ? QStringLiteral("Montage") : src.name) + " 9:16";
	autoReframe(q, progress);
	const QVector<TimelineWord> ws = timelineWords(q);
	if (!ws.isEmpty()) {
		q.subtitles = subtitlesFromWords(ws, 16, 1800);
		q.subtitleStyle = "pop";
		q.burnSubtitles = true;
	} else if (!q.subtitles.isEmpty()) {
		q.burnSubtitles = true;
	}
	return q;
}

} // namespace edit
