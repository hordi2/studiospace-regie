#include "montage.h"
#include "appsettings.h"
#include "ui/i18n.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <initializer_list>

extern "C" {
#include <libavformat/avformat.h>
}

namespace {
constexpr int kExportMix = 4; // libobs mix used for the sound of a rendered export (track 5)

QString base(const QString &file)
{
	const QFileInfo fi(file);
	return fi.absolutePath() + "/" + fi.completeBaseName();
}

QString folder()
{
	const QString d = appsettings::folder() + "/montage";
	QDir().mkpath(d);
	return d;
}

QString firstEncoder(std::initializer_list<const char *> ids)
{
	const char *id = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &id); ++i)
		for (const char *want : ids)
			if (strcmp(id, want) == 0)
				return QString::fromUtf8(want);
	return {};
}
} // namespace

bool Montage::Grade::isNeutral() const
{
	return light == 0 && contrast == 0 && saturation == 0 && gamma == 0 && hue == 0 && temperature == 0 &&
	       lut.isEmpty() && mask.isEmpty();
}

Montage::Montage(QObject *parent) : QObject(parent) {}

Montage::~Montage()
{
	// Closing the editor during an export: stop it now, nothing may call back.
	m_cancel = true;
	if (m_fast) {
		m_fast->wait();
		m_fast = nullptr;
	}
	if (m_output) {
		signal_handler_disconnect(obs_output_get_signal_handler(m_output), "stop", &Montage::onRenderStop, this);
		obs_output_force_stop(m_output);
		const QString path = m_renderPath;
		m_exporting = false;
		stopRender(false, {});
		QFile::remove(path);
	}
	close();
}

bool Montage::open(const QString &file)
{
	close();
	if (!QFileInfo::exists(file))
		return false;
	m_file = file;
	obs_data_t *s = obs_data_create();
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_string(s, "local_file", file.toUtf8().constData());
	obs_data_set_bool(s, "looping", false);
	obs_data_set_bool(s, "restart_on_activate", false);
	obs_data_set_bool(s, "close_when_inactive", false);
	obs_data_set_bool(s, "clear_on_media_end", false);
	m_media = obs_source_create_private("ffmpeg_source", "StudioSpace montage", s);
	obs_data_release(s);
	if (!m_media)
		return false;
	obs_source_set_audio_mixers(m_media, 0); // heard in the editor only (monitoring)
	obs_source_set_monitoring_type(m_media, OBS_MONITORING_TYPE_MONITOR_ONLY);

	m_color = obs_source_create_private("color_filter_v2", "Couleur", nullptr);
	m_lut = obs_source_create_private("clut_filter", "LUT", nullptr);
	m_mask = obs_source_create_private("mask_filter_v2", "Masque", nullptr);
	for (obs_source_t *f : {m_color, m_lut, m_mask})
		if (f)
			obs_source_filter_add(m_media, f);

	// A private video mix at the programme's size: it plays the file (and
	// carries its sound) while the editor is open, and feeds the export.
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	m_scene = obs_scene_create_private("StudioSpace montage");
	obs_sceneitem_t *item = obs_scene_add(m_scene, m_media);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	vec2 b;
	vec2_set(&b, float(ovi.base_width), float(ovi.base_height));
	obs_sceneitem_set_bounds(item, &b);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	m_view = obs_view_create();
	obs_view_set_source(m_view, 0, obs_scene_get_source(m_scene));
	m_video = obs_view_add2(m_view, &ovi);

	m_in = 0;
	m_out = -1;
	m_cuts.clear();
	m_grade = Grade();
	loadSidecars();
	applyGrade();
	// The file starts playing when the mix activates it: wait at the start.
	QTimer::singleShot(400, this, [this] {
		if (m_media)
			obs_source_media_play_pause(m_media, true);
		emit opened();
		emit changed();
	});
	return true;
}

void Montage::close()
{
	if (!m_media)
		return;
	if (m_view) {
		obs_view_remove(m_view);
		obs_view_set_source(m_view, 0, nullptr);
		obs_view_destroy(m_view);
		m_view = nullptr;
		m_video = nullptr;
	}
	obs_scene_release(m_scene);
	m_scene = nullptr;
	for (obs_source_t **f : {&m_color, &m_lut, &m_mask})
		if (*f) {
			obs_source_filter_remove(m_media, *f);
			obs_source_release(*f);
			*f = nullptr;
		}
	obs_source_release(m_media);
	m_media = nullptr;
	m_file.clear();
	m_markers.clear();
	m_subs.clear();
}

// --- Playback ----------------------------------------------------------------

qint64 Montage::durationMs() const
{
	return m_media ? std::max<int64_t>(0, obs_source_media_get_duration(m_media)) : 0;
}

qint64 Montage::positionMs() const
{
	return m_media ? std::max<int64_t>(0, obs_source_media_get_time(m_media)) : 0;
}

bool Montage::playing() const
{
	return m_media && obs_source_media_get_state(m_media) == OBS_MEDIA_STATE_PLAYING;
}

void Montage::play()
{
	if (!m_media)
		return;
	const obs_media_state st = obs_source_media_get_state(m_media);
	if (st == OBS_MEDIA_STATE_ENDED || st == OBS_MEDIA_STATE_STOPPED) {
		obs_source_media_restart(m_media);
		return;
	}
	obs_source_media_play_pause(m_media, false);
}

void Montage::pause()
{
	if (m_media)
		obs_source_media_play_pause(m_media, true);
}

void Montage::seek(qint64 ms)
{
	if (!m_media)
		return;
	ms = std::clamp<qint64>(ms, 0, std::max<qint64>(0, durationMs() - 40));
	if (obs_source_media_get_state(m_media) == OBS_MEDIA_STATE_ENDED) {
		obs_source_media_restart(m_media);
		obs_source_media_play_pause(m_media, true);
	}
	obs_source_media_set_time(m_media, ms);
}

// --- Passages ----------------------------------------------------------------

void Montage::setIn(qint64 ms)
{
	m_in = std::clamp<qint64>(ms, 0, outMs());
	save();
	emit changed();
}

void Montage::setOut(qint64 ms)
{
	m_out = std::clamp<qint64>(ms, m_in, durationMs());
	save();
	emit changed();
}

void Montage::addCut(qint64 a, qint64 b)
{
	if (b < a)
		std::swap(a, b);
	if (b - a < 100)
		return;
	m_cuts.push_back({a, b});
	std::sort(m_cuts.begin(), m_cuts.end(), [](const Range &x, const Range &y) { return x.a < y.a; });
	// Merge overlaps.
	QVector<Range> merged;
	for (const Range &r : m_cuts) {
		if (!merged.isEmpty() && r.a <= merged.last().b)
			merged.last().b = std::max(merged.last().b, r.b);
		else
			merged << r;
	}
	m_cuts = merged;
	save();
	emit changed();
}

void Montage::removeCut(int i)
{
	if (i < 0 || i >= m_cuts.size())
		return;
	m_cuts.removeAt(i);
	save();
	emit changed();
}

int Montage::importCutMarkers()
{
	QVector<qint64> marks;
	for (const Marker &m : m_markers)
		if (m.kind == "couper")
			marks << m.ms;
	std::sort(marks.begin(), marks.end());
	int added = 0;
	for (int i = 0; i < marks.size(); i += 2) {
		const qint64 a = marks[i];
		const qint64 b = i + 1 < marks.size() ? marks[i + 1] : std::min(durationMs(), a + 10000);
		addCut(a, b);
		++added;
	}
	return added;
}

QVector<Montage::Range> Montage::kept() const
{
	QVector<Range> out;
	qint64 pos = m_in;
	const qint64 end = outMs();
	for (const Range &c : m_cuts) {
		if (c.b <= pos)
			continue;
		if (c.a >= end)
			break;
		if (c.a > pos)
			out << Range{pos, c.a};
		pos = std::max(pos, c.b);
	}
	if (end > pos)
		out << Range{pos, end};
	return out;
}

qint64 Montage::keptMs() const
{
	qint64 t = 0;
	for (const Range &r : kept())
		t += r.b - r.a;
	return t;
}

// --- Sidecars: markers from the régie, subtitles, saved edit ---------------------

static qint64 srtTime(const QString &s)
{
	static const QRegularExpression re("(\\d+):(\\d+):(\\d+)[,.](\\d+)");
	const auto m = re.match(s);
	if (!m.hasMatch())
		return 0;
	return ((m.captured(1).toLongLong() * 60 + m.captured(2).toLongLong()) * 60 + m.captured(3).toLongLong()) *
		       1000 +
	       m.captured(4).toLongLong();
}

void Montage::loadSidecars()
{
	m_markers.clear();
	m_subs.clear();
	const QString b = base(m_file);
	QFile mk(b + ".reperes.json");
	if (mk.open(QIODevice::ReadOnly))
		for (const QJsonValue &v : QJsonDocument::fromJson(mk.readAll()).object().value("reperes").toArray()) {
			const QJsonObject o = v.toObject();
			m_markers << Marker{o.value("kind").toString(), qint64(o.value("ms").toDouble()),
					    o.value("shot").toString()};
		}
	QFile srt(b + ".srt");
	if (srt.open(QIODevice::ReadOnly | QIODevice::Text)) {
		const QStringList blocks = QString::fromUtf8(srt.readAll()).split(QRegularExpression("\\n\\s*\\n"));
		for (const QString &blk : blocks) {
			const QStringList lines = blk.trimmed().split('\n');
			for (int i = 0; i < lines.size(); ++i)
				if (lines[i].contains("-->")) {
					const QStringList ab = lines[i].split("-->");
					m_subs << SubLine{srtTime(ab.value(0)), srtTime(ab.value(1)), lines.mid(i + 1).join(' ').trimmed()};
					break;
				}
		}
	}
	QFile pj(b + ".montage.json");
	if (pj.open(QIODevice::ReadOnly)) {
		const QJsonObject o = QJsonDocument::fromJson(pj.readAll()).object();
		m_in = qint64(o.value("debut").toDouble());
		m_out = qint64(o.value("fin").toDouble(-1));
		for (const QJsonValue &v : o.value("coupes").toArray())
			m_cuts << Range{qint64(v.toObject().value("a").toDouble()), qint64(v.toObject().value("b").toDouble())};
		const QJsonObject g = o.value("couleur").toObject();
		m_grade.light = g.value("lumiere").toDouble();
		m_grade.contrast = g.value("contraste").toDouble();
		m_grade.saturation = g.value("saturation").toDouble();
		m_grade.gamma = g.value("gamma").toDouble();
		m_grade.hue = g.value("teinte").toDouble();
		m_grade.temperature = g.value("temperature").toDouble();
		m_grade.lut = g.value("lut").toString();
		m_grade.lutAmount = g.value("lut_intensite").toDouble(1.0);
		m_grade.mask = g.value("masque").toString();
		m_grade.maskSoftness = g.value("masque_douceur").toDouble(0.5);
	}
}

void Montage::save() const
{
	if (m_file.isEmpty())
		return;
	QJsonArray cuts;
	for (const Range &r : m_cuts)
		cuts.append(QJsonObject{{"a", double(r.a)}, {"b", double(r.b)}});
	const QJsonObject g{{"lumiere", m_grade.light},       {"contraste", m_grade.contrast},
			    {"saturation", m_grade.saturation}, {"gamma", m_grade.gamma},
			    {"teinte", m_grade.hue},            {"temperature", m_grade.temperature},
			    {"lut", m_grade.lut},               {"lut_intensite", m_grade.lutAmount},
			    {"masque", m_grade.mask},           {"masque_douceur", m_grade.maskSoftness}};
	QFile f(base(m_file) + ".montage.json");
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(QJsonObject{{"debut", double(m_in)}, {"fin", double(m_out)}, {"coupes", cuts}, {"couleur", g}})
				.toJson());
}

// --- Colour, looks and mask --------------------------------------------------------

void Montage::setGrade(const Grade &g)
{
	m_grade = g;
	applyGrade();
	save();
	emit changed();
}

void Montage::applyGrade()
{
	if (!m_media)
		return;
	if (m_color) {
		obs_data_t *s = obs_data_create();
		obs_data_set_double(s, "brightness", m_grade.light * 0.25);
		obs_data_set_double(s, "contrast", m_grade.contrast * 2.0);
		obs_data_set_double(s, "saturation", m_grade.saturation > 0 ? m_grade.saturation * 2.0 : m_grade.saturation);
		obs_data_set_double(s, "gamma", m_grade.gamma * 1.5);
		obs_data_set_double(s, "hue_shift", m_grade.hue);
		const double t = m_grade.temperature;
		const int r = int(255 * (t < 0 ? 1.0 + 0.22 * t : 1.0));
		const int gch = int(255 * (1.0 - 0.06 * std::fabs(t)));
		const int bl = int(255 * (t > 0 ? 1.0 - 0.22 * t : 1.0));
		obs_data_set_int(s, "color_multiply", (0xFFll << 24) | (bl << 16) | (gch << 8) | r);
		obs_source_update(m_color, s);
		obs_data_release(s);
	}
	if (m_lut) {
		obs_source_set_enabled(m_lut, !m_grade.lut.isEmpty());
		if (!m_grade.lut.isEmpty()) {
			obs_data_t *s = obs_data_create();
			obs_data_set_string(s, "image_path", m_grade.lut.toUtf8().constData());
			obs_data_set_double(s, "clut_amount", m_grade.lutAmount);
			obs_source_update(m_lut, s);
			obs_data_release(s);
		}
	}
	writeMask();
}

void Montage::writeMask()
{
	if (!m_mask)
		return;
	obs_source_set_enabled(m_mask, !m_grade.mask.isEmpty());
	if (m_grade.mask.isEmpty())
		return;
	const int soft = int(std::round(m_grade.maskSoftness * 20)) * 5;
	const QString path = QString("%1/masque2_%2_%3.png").arg(folder(), m_grade.mask).arg(soft);
	if (!QFileInfo::exists(path)) {
		const int W = 1920, H = 1080;
		QImage img(W, H, QImage::Format_RGB32);
		img.fill(Qt::white);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing);
		const double s = soft / 100.0;
		if (m_grade.mask == "vignette") {
			QRadialGradient g(W / 2.0, H / 2.0, std::hypot(W / 2.0, H / 2.0));
			g.setColorAt(0.0, Qt::white);
			g.setColorAt(std::clamp(0.6 - 0.35 * s, 0.15, 0.85), Qt::white);
			g.setColorAt(1.0, QColor(10, 10, 10));
			p.fillRect(img.rect(), g);
		} else if (m_grade.mask == "cercle") {
			img.fill(Qt::black);
			const double r = H * 0.46;
			QRadialGradient g(W / 2.0, H / 2.0, r);
			g.setColorAt(0.0, Qt::white);
			g.setColorAt(std::clamp(1.0 - 0.5 * s, 0.4, 0.995), Qt::white);
			g.setColorAt(1.0, Qt::black);
			p.setPen(Qt::NoPen);
			p.setBrush(g);
			p.drawEllipse(QPointF(W / 2.0, H / 2.0), r, r);
		} else if (m_grade.mask == "cinema") {
			const int bar = int((H - W / 2.39) / 2);
			p.fillRect(0, 0, W, bar, Qt::black);
			p.fillRect(0, H - bar, W, bar, Qt::black);
		}
		p.end();
		img.save(path);
	}
	obs_data_t *st = obs_data_create();
	obs_data_set_string(st, "type", "blend_mul_filter.effect");
	obs_data_set_string(st, "image_path", path.toUtf8().constData());
	obs_data_set_bool(st, "stretch", true);
	obs_source_update(m_mask, st);
	obs_data_release(st);
}

QStringList Montage::builtInLooks()
{
	return {T("Chaud"), T("Froid"), T("Noir et blanc"), T("Ciné"), T("Doux")};
}

QString Montage::lookFile(const QString &name)
{
	const QStringList names = builtInLooks();
	const int k = int(names.indexOf(name));
	if (k < 0)
		return {};
	const QString path = QString("%1/look_%2.cube").arg(folder()).arg(k);
	if (QFileInfo::exists(path))
		return path;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
		return {};
	QTextStream out(&f);
	const int N = 17;
	out << "TITLE \"StudioSpace " << name << "\"\nLUT_3D_SIZE " << N << "\n";
	auto clamp = [](double v) { return std::clamp(v, 0.0, 1.0); };
	auto scurve = [](double v) { return v + 0.12 * (v - 0.5) * (1 - std::fabs(2 * v - 1)) * 2; };
	for (int bi = 0; bi < N; ++bi)
		for (int gi = 0; gi < N; ++gi)
			for (int ri = 0; ri < N; ++ri) {
				double r = ri / double(N - 1), g = gi / double(N - 1), b = bi / double(N - 1);
				const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
				switch (k) {
				case 0: // warm
					r = r * 1.06 + 0.02;
					b = b * 0.88;
					break;
				case 1: // cold
					r = r * 0.9;
					b = b * 1.08 + 0.03;
					break;
				case 2: // black and white, a little contrast
					r = g = b = scurve(l);
					break;
				case 3: { // cinema: teal shadows, warm highlights, S curve
					const double sh = 1 - l, hi = l;
					r = scurve(r) - 0.05 * sh + 0.06 * hi;
					g = scurve(g) + 0.02 * sh + 0.02 * hi;
					b = scurve(b) + 0.07 * sh - 0.06 * hi;
					break;
				}
				case 4: // soft: lifted blacks, less saturation
					r = 0.06 + 0.9 * (l + (r - l) * 0.8);
					g = 0.06 + 0.9 * (l + (g - l) * 0.8);
					b = 0.07 + 0.9 * (l + (b - l) * 0.8);
					break;
				}
				out << QString::number(clamp(r), 'f', 5) << ' ' << QString::number(clamp(g), 'f', 5) << ' '
				    << QString::number(clamp(b), 'f', 5) << '\n';
			}
	return path;
}

// --- Export: fast copy -------------------------------------------------------------

static bool copySegments(const QString &inPath, const QString &outPath, const QVector<Montage::Range> &keep,
			 const std::function<void(double)> &progress, const std::atomic<bool> &cancel, QString *err)
{
	AVFormatContext *ic = nullptr, *oc = nullptr;
	auto fail = [&](const QString &e) {
		if (err)
			*err = e;
		if (oc) {
			if (!(oc->oformat->flags & AVFMT_NOFILE))
				avio_closep(&oc->pb);
			avformat_free_context(oc);
		}
		avformat_close_input(&ic);
		return false;
	};
	if (avformat_open_input(&ic, inPath.toUtf8().constData(), nullptr, nullptr) < 0)
		return fail(T("Le fichier ne s'ouvre pas."));
	if (avformat_find_stream_info(ic, nullptr) < 0)
		return fail(T("Le fichier est illisible."));
	if (avformat_alloc_output_context2(&oc, nullptr, nullptr, outPath.toUtf8().constData()) < 0 || !oc)
		return fail(T("Format de sortie inconnu."));
	QVector<int> map(int(ic->nb_streams), -1);
	int videoIn = -1;
	for (unsigned i = 0; i < ic->nb_streams; ++i) {
		const AVCodecParameters *par = ic->streams[i]->codecpar;
		if (par->codec_type != AVMEDIA_TYPE_VIDEO && par->codec_type != AVMEDIA_TYPE_AUDIO)
			continue;
		if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
			if (videoIn >= 0)
				continue;
			videoIn = int(i);
		}
		AVStream *os = avformat_new_stream(oc, nullptr);
		avcodec_parameters_copy(os->codecpar, par);
		os->codecpar->codec_tag = 0;
		os->time_base = ic->streams[i]->time_base;
		map[int(i)] = os->index;
	}
	if (!(oc->oformat->flags & AVFMT_NOFILE) && avio_open(&oc->pb, outPath.toUtf8().constData(), AVIO_FLAG_WRITE) < 0)
		return fail(T("Impossible d'écrire le fichier."));
	if (avformat_write_header(oc, nullptr) < 0)
		return fail(T("Ce format ne peut pas contenir ces images ou ce son : essayez .mkv."));

	const int64_t fileStart = ic->start_time == AV_NOPTS_VALUE ? 0 : ic->start_time;
	QVector<int64_t> lastDts(int(oc->nb_streams), INT64_MIN);
	double total = 0, done = 0;
	for (const auto &r : keep)
		total += double(r.b - r.a);
	int64_t outOffset = 0; // µs
	AVPacket *pkt = av_packet_alloc();
	for (const auto &seg : keep) {
		const int64_t segA = seg.a * 1000, segB = seg.b * 1000;
		av_seek_frame(ic, -1, segA + fileStart, AVSEEK_FLAG_BACKWARD);
		int64_t start = AV_NOPTS_VALUE, end = AV_NOPTS_VALUE, last = AV_NOPTS_VALUE;
		while (!cancel && av_read_frame(ic, pkt) >= 0) {
			const int si = pkt->stream_index;
			const int oi = si < map.size() ? map[si] : -1;
			if (oi < 0) {
				av_packet_unref(pkt);
				continue;
			}
			const AVRational tb = ic->streams[si]->time_base;
			const int64_t raw = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
			if (raw == AV_NOPTS_VALUE) {
				av_packet_unref(pkt);
				continue;
			}
			const int64_t t = av_rescale_q(raw, tb, AV_TIME_BASE_Q) - fileStart;
			const bool key = pkt->flags & AV_PKT_FLAG_KEY;
			// Whole groups of pictures only, so every join decodes cleanly: a
			// passage starts on the first key frame at its start and ends on the
			// first key frame at its end (both move by less than one group).
			if (start == AV_NOPTS_VALUE) {
				if (videoIn < 0)
					start = segA;
				else if (si == videoIn && key && t >= segA - 300000 && t < segB)
					start = t;
				else if (si == videoIn && t >= segB)
					break; // no key frame inside this passage
				else {
					av_packet_unref(pkt);
					continue;
				}
			}
			if (t < start) {
				av_packet_unref(pkt);
				continue;
			}
			if ((videoIn < 0 && t >= segB) || (si == videoIn && key && t >= segB)) {
				end = t;
				av_packet_unref(pkt);
				break;
			}
			const AVRational otb = oc->streams[oi]->time_base;
			const int64_t shift = av_rescale_q(outOffset - start - fileStart, AV_TIME_BASE_Q, tb);
			if (pkt->pts != AV_NOPTS_VALUE)
				pkt->pts += shift;
			if (pkt->dts != AV_NOPTS_VALUE)
				pkt->dts += shift;
			av_packet_rescale_ts(pkt, tb, otb);
			if (pkt->dts != AV_NOPTS_VALUE) {
				if (pkt->dts <= lastDts[oi])
					pkt->dts = lastDts[oi] + 1;
				if (pkt->pts != AV_NOPTS_VALUE && pkt->pts < pkt->dts)
					pkt->pts = pkt->dts;
				lastDts[oi] = pkt->dts;
			}
			pkt->stream_index = oi;
			pkt->pos = -1;
			if (si == videoIn || videoIn < 0)
				last = t;
			if (si == videoIn || videoIn < 0)
				progress(std::clamp((done + double(t - start) / 1000.0) / std::max(1.0, total), 0.0, 1.0));
			av_interleaved_write_frame(oc, pkt);
		}
		av_packet_unref(pkt);
		if (start == AV_NOPTS_VALUE)
			continue; // nothing kept from this passage
		if (end == AV_NOPTS_VALUE) // end of the file
			end = last == AV_NOPTS_VALUE ? segB : last + 40000;
		outOffset += end - start;
		done += double(seg.b - seg.a);
	}
	av_packet_free(&pkt);
	av_write_trailer(oc);
	if (!(oc->oformat->flags & AVFMT_NOFILE))
		avio_closep(&oc->pb);
	avformat_free_context(oc);
	avformat_close_input(&ic);
	if (cancel) {
		QFile::remove(outPath);
		if (err)
			*err = T("Export annulé.");
		return false;
	}
	return true;
}

bool Montage::exportFast(const QString &path, QString *error)
{
	if (m_exporting || m_file.isEmpty()) {
		if (error)
			*error = T("Un export est déjà en cours.");
		return false;
	}
	const QVector<Range> keep = kept();
	if (keep.isEmpty()) {
		if (error)
			*error = T("Il ne reste rien à exporter.");
		return false;
	}
	m_exporting = true;
	m_cancel = false;
	const QString in = m_file;
	QThread *t = QThread::create([this, in, path, keep] {
		QString err;
		const bool ok = copySegments(
			in, path, keep,
			[this](double f) {
				static thread_local double last = -1;
				if (f - last < 0.01 && f < 1.0)
					return;
				last = f;
				QMetaObject::invokeMethod(this, [this, f] { emit exportProgress(f); }, Qt::QueuedConnection);
			},
			m_cancel, &err);
		QMetaObject::invokeMethod(
			this,
			[this, ok, path, err] {
				m_exporting = false;
				emit exportFinished(ok, ok ? path : err);
			},
			Qt::QueuedConnection);
	});
	m_fast = t;
	connect(t, &QThread::finished, this, [this, t] {
		if (m_fast == t)
			m_fast = nullptr;
		t->deleteLater();
	});
	t->start();
	return true;
}

// --- Export: real-time render with colour and mask ------------------------------------

bool Montage::exportRender(const QString &path, QString *error)
{
	auto fail = [error](const QString &e) {
		if (error)
			*error = e;
		return false;
	};
	if (m_exporting || !m_media || !m_video)
		return fail(T("Un export est déjà en cours."));
	m_renderSegs = kept();
	if (m_renderSegs.isEmpty())
		return fail(T("Il ne reste rien à exporter."));
	const QString vid = firstEncoder({"com.apple.videotoolbox.videoencoder.ave.avc", "obs_nvenc_h264_tex", "jim_nvenc",
					  "h264_texture_amf", "obs_qsv11_v2", "obs_x264"});
	if (vid.isEmpty())
		return fail(T("Aucun encodeur vidéo sur cet ordinateur."));
	obs_data_t *vs = obs_data_create();
	obs_data_set_string(vs, "rate_control", "VBR");
	obs_data_set_int(vs, "bitrate", 16000);
	obs_data_set_int(vs, "keyint_sec", 2);
	obs_data_set_string(vs, "profile", "high");
	if (vid == "obs_x264")
		obs_data_set_string(vs, "preset", "veryfast");
	m_venc = obs_video_encoder_create(vid.toUtf8().constData(), "StudioSpace montage vidéo", vs, nullptr);
	obs_data_release(vs);
	obs_encoder_set_video(m_venc, m_video);
	obs_data_t *as = obs_data_create();
	obs_data_set_int(as, "bitrate", 192);
	m_aenc = obs_audio_encoder_create("ffmpeg_aac", "StudioSpace montage audio", as, kExportMix, nullptr);
	obs_data_release(as);
	obs_encoder_set_audio(m_aenc, obs_get_audio());
	obs_data_t *os = obs_data_create();
	obs_data_set_string(os, "path", path.toUtf8().constData());
	m_output = obs_output_create("ffmpeg_muxer", "StudioSpace montage export", os, nullptr);
	obs_data_release(os);
	if (!m_venc || !m_aenc || !m_output) {
		stopRender(false, {});
		return fail(T("L'export n'a pas pu se préparer."));
	}
	obs_output_set_video_encoder(m_output, m_venc);
	obs_output_set_audio_encoder(m_output, m_aenc, 0);
	signal_handler_connect(obs_output_get_signal_handler(m_output), "stop", &Montage::onRenderStop, this);

	pause();
	seek(m_renderSegs.first().a);
	// Mix 5 may carry a desk track: free it for the export, put it back after.
	m_borrowed.clear();
	obs_enum_sources(
		[](void *d, obs_source_t *src) {
			const uint32_t mx = obs_source_get_audio_mixers(src);
			if (mx & (1u << kExportMix)) {
				static_cast<QVector<QPair<obs_weak_source_t *, uint32_t>> *>(d)->append(
					{obs_source_get_weak_source(src), mx});
				obs_source_set_audio_mixers(src, mx & ~(1u << kExportMix));
			}
			return true;
		},
		&m_borrowed);
	obs_source_set_audio_mixers(m_media, 1u << kExportMix);
	m_renderSeg = 0;
	m_renderDone = 0;
	m_renderPath = path;
	m_exporting = true;
	m_cancel = false;
	QTimer::singleShot(300, this, [this] {
		if (!m_output)
			return;
		if (!obs_output_start(m_output)) {
			stopRender(false, T("L'export n'a pas démarré."));
			return;
		}
		play();
		if (!m_renderTimer) {
			m_renderTimer = new QTimer(this);
			connect(m_renderTimer, &QTimer::timeout, this, [this] {
				if (!m_exporting || !m_output)
					return;
				if (m_cancel) {
					obs_output_stop(m_output);
					return;
				}
				const Range &seg = m_renderSegs[m_renderSeg];
				const qint64 pos = positionMs();
				const qint64 total = std::max<qint64>(1, keptMs());
				emit exportProgress(double(m_renderDone + std::clamp(pos - seg.a, 0ll, seg.b - seg.a)) / total);
				const bool ended = obs_source_media_get_state(m_media) == OBS_MEDIA_STATE_ENDED;
				if (pos >= seg.b - 20 || ended) {
					m_renderDone += seg.b - seg.a;
					if (++m_renderSeg >= m_renderSegs.size()) {
						pause();
						obs_output_stop(m_output);
						return;
					}
					seek(m_renderSegs[m_renderSeg].a);
				}
			});
		}
		m_renderTimer->start(20);
	});
	return true;
}

void Montage::onRenderStop(void *data, calldata_t *cd)
{
	auto *self = static_cast<Montage *>(data);
	const int code = int(calldata_int(cd, "code"));
	QMetaObject::invokeMethod(
		self,
		[self, code] {
			if (self->m_cancel)
				self->stopRender(false, T("Export annulé."));
			else
				self->stopRender(code == OBS_OUTPUT_SUCCESS, code == OBS_OUTPUT_SUCCESS ? self->m_renderPath
													  : T("L'export s'est arrêté."));
		},
		Qt::QueuedConnection);
}

void Montage::stopRender(bool ok, const QString &msg)
{
	if (m_renderTimer)
		m_renderTimer->stop();
	if (m_output) {
		signal_handler_disconnect(obs_output_get_signal_handler(m_output), "stop", &Montage::onRenderStop, this);
		obs_output_release(m_output);
		m_output = nullptr;
	}
	obs_encoder_release(m_venc);
	obs_encoder_release(m_aenc);
	m_venc = m_aenc = nullptr;
	if (m_media)
		obs_source_set_audio_mixers(m_media, 0);
	for (const auto &b : m_borrowed) {
		if (obs_source_t *src = obs_weak_source_get_source(b.first)) {
			obs_source_set_audio_mixers(src, b.second);
			obs_source_release(src);
		}
		obs_weak_source_release(b.first);
	}
	m_borrowed.clear();
	const bool was = m_exporting;
	m_exporting = false;
	if (was && !msg.isEmpty()) {
		if (!ok && m_cancel)
			QFile::remove(m_renderPath);
		emit exportFinished(ok, msg);
	}
}

void Montage::cancelExport()
{
	if (!m_exporting)
		return;
	m_cancel = true;
}

QStringList Montage::recentFiles(const QString &dir)
{
	QFileInfoList all;
	for (const QString &d : {dir, dir + "/" + T("Moments forts")}) {
		QDir q(d);
		all << q.entryInfoList({"*.mkv", "*.mp4", "*.mov"}, QDir::Files, QDir::Time);
	}
	std::sort(all.begin(), all.end(),
		  [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
	QStringList out;
	for (const QFileInfo &fi : all) {
		if (fi.completeBaseName().endsWith(".montage") || out.size() >= 40)
			continue;
		out << fi.absoluteFilePath();
	}
	return out;
}
