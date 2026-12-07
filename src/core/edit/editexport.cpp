#include "editexport.h"
#include "editaudio.h"
#include "editrender.h"
#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <QFile>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace edit {

QStringList encoderCandidates(const QString &codec, bool gpu)
{
	if (codec == "prores")
		return {"prores_ks", "prores"};
	const bool hevc = codec == "h265";
	const QString v = hevc ? "hevc" : "h264";
	QStringList hw, sw;
#if defined(__APPLE__)
	hw = {v + "_videotoolbox"};
#elif defined(_WIN32)
	hw = {v + "_nvenc", v + "_qsv", v + "_amf"};
#else
	hw = {v + "_nvenc"};
#endif
	sw = {hevc ? QStringLiteral("libx265") : QStringLiteral("libx264")};
#if defined(_WIN32)
	sw << v + "_mf";
#endif
	if (!hevc)
		sw << "h264";
	return gpu ? hw + sw : sw + hw;
}

QStringList videoEncoderCandidates() { return encoderCandidates("h264", true); }

QString codecExtension(const QString &codec) { return codec == "prores" ? QStringLiteral("mov") : QStringLiteral("mp4"); }

QString youtubeChapters(const Project &p)
{
	QVector<Repere> ch;
	for (const Repere &r : p.reperes)
		if (r.kind == "chapitre")
			ch.push_back(r);
	std::sort(ch.begin(), ch.end(), [](const Repere &a, const Repere &b) { return a.ms < b.ms; });
	// YouTube: the first at 0:00, each at least 10 s after the previous.
	QVector<Repere> keep;
	for (const Repere &r : ch) {
		if (!keep.isEmpty() && r.ms - keep.last().ms < 10000)
			continue;
		keep.push_back(r);
	}
	if (keep.isEmpty())
		return QString();
	if (keep.first().ms > 0) {
		if (keep.first().ms < 10000)
			keep.first().ms = 0;
		else
			keep.prepend({0, "chapitre", QStringLiteral("Introduction")});
	}
	if (keep.size() < 3)
		return QString();
	const bool hours = p.duration() >= 3600000;
	QStringList lines;
	for (int i = 0; i < keep.size(); ++i) {
		const qint64 s = keep[i].ms / 1000;
		const QString t = hours ? QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'))
					: QString("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
		const QString title = keep[i].title.trimmed().isEmpty() ? QStringLiteral("Chapitre %1").arg(i + 1) : keep[i].title.trimmed();
		lines << t + " " + title;
	}
	return lines.join('\n') + '\n';
}

namespace {

struct Encoder {
	AVFormatContext *fmt = nullptr;
	AVCodecContext *venc = nullptr, *aenc = nullptr;
	AVStream *vst = nullptr, *ast = nullptr;
	SwsContext *sws = nullptr;
	AVFrame *vframe = nullptr, *aframe = nullptr;
	AVPacket *pkt = nullptr;
	QString encoderName;
	int64_t vpts = 0, apts = 0;

	~Encoder()
	{
		sws_freeContext(sws);
		av_frame_free(&vframe);
		av_frame_free(&aframe);
		av_packet_free(&pkt);
		avcodec_free_context(&venc);
		avcodec_free_context(&aenc);
		if (fmt) {
			if (fmt->pb)
				avio_closep(&fmt->pb);
			avformat_free_context(fmt);
		}
	}

	bool drain(AVCodecContext *enc, AVStream *st)
	{
		for (;;) {
			const int r = avcodec_receive_packet(enc, pkt);
			if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
				return true;
			if (r < 0)
				return false;
			av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
			pkt->stream_index = st->index;
			if (av_interleaved_write_frame(fmt, pkt) < 0)
				return false;
		}
	}

	bool openVideo(int w, int h, double fps, double mbps, const QString &codecId, bool gpu, QString *err)
	{
		const AVRational rate = av_d2q(fps, 100000);
		const bool prores = codecId == "prores";
		for (const QString &name : encoderCandidates(codecId, gpu)) {
			const AVCodec *codec = avcodec_find_encoder_by_name(name.toUtf8().constData());
			if (!codec)
				continue;
			AVCodecContext *c = avcodec_alloc_context3(codec);
			c->width = w;
			c->height = h;
			c->time_base = av_inv_q(rate);
			c->framerate = rate;
			c->gop_size = int(fps * 2);
			c->max_b_frames = 2;
			c->pix_fmt = prores ? AV_PIX_FMT_YUV422P10LE : AV_PIX_FMT_YUV420P;
			if (!prores && codec->pix_fmts) {
				bool has420 = false;
				for (const AVPixelFormat *f = codec->pix_fmts; *f != AV_PIX_FMT_NONE; ++f)
					has420 |= *f == AV_PIX_FMT_YUV420P;
				if (!has420)
					c->pix_fmt = codec->pix_fmts[0];
			}
			if (prores) {
				c->max_b_frames = 0;
				c->gop_size = 0;
			} else {
				// H.265 gives the same picture for about 60 % of the bits.
				const double m = codecId == "h265" ? mbps * 0.6 : mbps;
				c->bit_rate = int64_t(m * 1e6);
				c->rc_max_rate = int64_t(m * 1.5e6);
				c->rc_buffer_size = int(m * 2e6);
			}
			c->color_primaries = AVCOL_PRI_BT709;
			c->color_trc = AVCOL_TRC_BT709;
			c->colorspace = AVCOL_SPC_BT709;
			c->color_range = AVCOL_RANGE_MPEG;
			c->thread_count = 0;
			if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
				c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
			AVDictionary *opts = nullptr;
			if (name == "libx264") {
				av_dict_set(&opts, "preset", "veryfast", 0);
				av_dict_set(&opts, "profile", "high", 0);
			} else if (name == "libx265") {
				av_dict_set(&opts, "preset", "fast", 0);
				av_dict_set(&opts, "x265-params", "log-level=error", 0);
			} else if (name.endsWith("_nvenc")) {
				av_dict_set(&opts, "preset", "p5", 0);
			} else if (name.endsWith("_videotoolbox")) {
				av_dict_set(&opts, "allow_sw", "1", 0);
			} else if (name == "prores_ks") {
				av_dict_set(&opts, "profile", "3", 0); // 422 HQ
				av_dict_set(&opts, "vendor", "apl0", 0);
			}
			if (codecId == "h265")
				c->codec_tag = MKTAG('h', 'v', 'c', '1'); // plays on Apple devices
			const int r = avcodec_open2(c, codec, &opts);
			av_dict_free(&opts);
			if (r < 0) {
				avcodec_free_context(&c);
				continue;
			}
			venc = c;
			encoderName = name;
			break;
		}
		if (!venc) {
			if (err)
				*err = QStringLiteral("no %1 encoder").arg(codecId);
			return false;
		}
		vst = avformat_new_stream(fmt, nullptr);
		vst->time_base = venc->time_base;
		vst->avg_frame_rate = venc->framerate;
		avcodec_parameters_from_context(vst->codecpar, venc);
		vframe = av_frame_alloc();
		vframe->format = venc->pix_fmt;
		vframe->width = w;
		vframe->height = h;
		av_frame_get_buffer(vframe, 0);
		sws = sws_getContext(w, h, AV_PIX_FMT_BGRA, w, h, venc->pix_fmt, SWS_BICUBIC, nullptr, nullptr, nullptr);
		const int *coeffs = sws_getCoefficients(SWS_CS_ITU709);
		sws_setColorspaceDetails(sws, coeffs, 1, coeffs, 0, 0, 1 << 16, 1 << 16);
		return sws != nullptr;
	}

	bool openAudio(bool pcm, QString *err)
	{
		const AVCodec *codec = avcodec_find_encoder(pcm ? AV_CODEC_ID_PCM_S16LE : AV_CODEC_ID_AAC);
		if (!codec) {
			if (err)
				*err = QStringLiteral("no AAC encoder");
			return false;
		}
		aenc = avcodec_alloc_context3(codec);
		aenc->sample_rate = 48000;
		AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
		av_channel_layout_copy(&aenc->ch_layout, &stereo);
		aenc->sample_fmt = pcm ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
		if (!pcm)
			aenc->bit_rate = 192000;
		aenc->time_base = {1, 48000};
		if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
			aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
		if (avcodec_open2(aenc, codec, nullptr) < 0) {
			if (err)
				*err = QStringLiteral("AAC encoder failed");
			return false;
		}
		ast = avformat_new_stream(fmt, nullptr);
		ast->time_base = aenc->time_base;
		avcodec_parameters_from_context(ast->codecpar, aenc);
		aframe = av_frame_alloc();
		aframe->format = aenc->sample_fmt;
		aframe->nb_samples = aenc->frame_size > 0 ? aenc->frame_size : 1024;
		aframe->sample_rate = 48000;
		av_channel_layout_copy(&aframe->ch_layout, &stereo);
		av_frame_get_buffer(aframe, 0);
		return true;
	}

	bool writeVideo(const QImage &img)
	{
		av_frame_make_writable(vframe);
		const uint8_t *src[4] = {img.constBits(), nullptr, nullptr, nullptr};
		const int stride[4] = {int(img.bytesPerLine()), 0, 0, 0};
		sws_scale(sws, src, stride, 0, img.height(), vframe->data, vframe->linesize);
		vframe->pts = vpts++;
		if (avcodec_send_frame(venc, vframe) < 0)
			return false;
		return drain(venc, vst);
	}

	bool writeAudio(const float *interleaved)
	{
		av_frame_make_writable(aframe);
		if (aframe->format == AV_SAMPLE_FMT_S16) {
			auto *d = reinterpret_cast<int16_t *>(aframe->data[0]);
			for (int i = 0; i < aframe->nb_samples * 2; ++i)
				d[i] = int16_t(std::lround(std::clamp(interleaved[i], -1.f, 1.f) * 32767));
		} else {
			float *l = reinterpret_cast<float *>(aframe->data[0]);
			float *r = reinterpret_cast<float *>(aframe->data[1]);
			for (int i = 0; i < aframe->nb_samples; ++i) {
				l[i] = interleaved[i * 2];
				r[i] = interleaved[i * 2 + 1];
			}
		}
		aframe->pts = apts;
		apts += aframe->nb_samples;
		if (avcodec_send_frame(aenc, aframe) < 0)
			return false;
		return drain(aenc, ast);
	}
};

} // namespace

ExportResult exportProject(const Project &source, const ExportSettings &s, const std::function<bool(double)> &progress)
{
	ExportResult res;
	QElapsedTimer clock;
	clock.start();
	// Loudness: the whole film brought to the target (-14 LUFS for YouTube).
	Project p = source;
	if (p.master.normalize && s.from <= 0 && s.to < 0) {
		const double lufs = measureLoudness(p, nullptr, [&](double) { return !progress || progress(0.0); });
		if (lufs > -60)
			p.master.gainDb = std::clamp(p.master.target - lufs, -20.0, 20.0);
		res.loudness = lufs > -60 ? lufs + p.master.gainDb : -70;
	}
	const int w = p.width & ~1, h = p.height & ~1;
	const double fps = std::clamp(p.fps, 10.0, 120.0);
	const qint64 from = std::max<qint64>(0, s.from);
	const qint64 to = s.to < 0 ? p.duration() : std::min(s.to, p.duration());
	if (to <= from) {
		res.error = QStringLiteral("empty timeline");
		return res;
	}
	double mbps = s.bitrateMbps;
	if (mbps <= 0) // ~0.11 bit per pixel at 30 fps: 4K30 ≈ 45 Mb/s, 1080p30 ≈ 12 Mb/s
		mbps = std::clamp(w * double(h) * fps * 0.11 / 1e6 * (fps > 40 ? 0.75 : 1.0), 4.0, 120.0);

	Encoder enc;
	const QByteArray path = s.path.toUtf8();
	const bool prores = s.codec == "prores";
	if (avformat_alloc_output_context2(&enc.fmt, nullptr, prores ? "mov" : "mp4", path.constData()) < 0 || !enc.fmt) {
		res.error = QStringLiteral("cannot create file");
		return res;
	}
	if (!enc.openVideo(w, h, fps, mbps, s.codec, s.gpu, &res.error) || !enc.openAudio(prores, &res.error))
		return res;
	// Chapters (players and YouTube read them from the file).
	if (s.chapters) {
		QVector<Repere> ch;
		for (const Repere &r : p.reperes)
			if (r.kind == "chapitre" && r.ms >= from && r.ms < to)
				ch.push_back(r);
		std::sort(ch.begin(), ch.end(), [](const Repere &a, const Repere &b) { return a.ms < b.ms; });
		for (int i = 0; i < ch.size(); ++i) {
			AVChapter *c = static_cast<AVChapter *>(av_mallocz(sizeof(AVChapter)));
			c->id = i + 1;
			c->time_base = {1, 1000};
			c->start = ch[i].ms - from;
			c->end = (i + 1 < ch.size() ? ch[i + 1].ms : to) - from;
			const QString title = ch[i].title.isEmpty() ? QStringLiteral("Chapitre %1").arg(i + 1) : ch[i].title;
			av_dict_set(&c->metadata, "title", title.toUtf8().constData(), 0);
			av_dynarray_add(&enc.fmt->chapters, reinterpret_cast<int *>(&enc.fmt->nb_chapters), c);
		}
	}
	res.encoder = enc.encoderName;
	enc.pkt = av_packet_alloc();
	if (avio_open(&enc.fmt->pb, path.constData(), AVIO_FLAG_WRITE) < 0) {
		res.error = QStringLiteral("cannot write file");
		return res;
	}
	AVDictionary *mux = nullptr;
	av_dict_set(&mux, "movflags", "+faststart", 0);
	if (avformat_write_header(enc.fmt, &mux) < 0) {
		av_dict_free(&mux);
		res.error = QStringLiteral("header failed");
		return res;
	}
	av_dict_free(&mux);

	// Rendering (this thread) and encoding (worker) overlap through a small queue.
	std::mutex mx;
	std::condition_variable cv;
	std::deque<QImage> queue;
	bool done = false, failed = false;
	AudioMix audio;
	const int aFrame = enc.aframe->nb_samples;
	std::vector<float> abuf(aFrame * 2);
	qint64 audioSamples = 0;
	const qint64 frames = qint64(std::ceil((to - from) * fps / 1000.0));

	std::thread worker([&] {
		for (;;) {
			QImage img;
			{
				std::unique_lock<std::mutex> lock(mx);
				cv.wait(lock, [&] { return !queue.empty() || done; });
				if (queue.empty())
					break;
				img = std::move(queue.front());
				queue.pop_front();
			}
			cv.notify_all();
			if (!failed && !enc.writeVideo(img))
				failed = true;
			// Sound up to the end of this picture.
			const qint64 wantSamples = qint64(enc.vpts * 48000.0 / fps);
			while (!failed && audioSamples < wantSamples) {
				audio.mix(p, from + qint64(audioSamples * 1000.0 / 48000.0), aFrame, abuf.data());
				if (!enc.writeAudio(abuf.data()))
					failed = true;
				audioSamples += aFrame;
			}
		}
	});

	Renderer renderer;
	bool cancelled = false;
	for (qint64 i = 0; i < frames && !failed; ++i) {
		const qint64 ms = from + qint64(std::llround(i * 1000.0 / fps));
		QImage img = renderer.render(p, ms, w, h);
		if (img.format() != QImage::Format_RGB32)
			img = img.convertToFormat(QImage::Format_RGB32);
		{
			std::unique_lock<std::mutex> lock(mx);
			cv.wait(lock, [&] { return queue.size() < 4; });
			queue.push_back(std::move(img));
		}
		cv.notify_all();
		if (progress && !progress(double(i + 1) / frames)) {
			cancelled = true;
			break;
		}
	}
	{
		std::lock_guard<std::mutex> lock(mx);
		done = true;
	}
	cv.notify_all();
	worker.join();

	if (!failed && !cancelled) {
		avcodec_send_frame(enc.venc, nullptr);
		enc.drain(enc.venc, enc.vst);
		avcodec_send_frame(enc.aenc, nullptr);
		enc.drain(enc.aenc, enc.ast);
		av_write_trailer(enc.fmt);
	}
	if (enc.fmt->pb)
		avio_closep(&enc.fmt->pb);
	if (failed || cancelled) {
		QFile::remove(s.path);
		res.error = cancelled ? QStringLiteral("cancelled") : QStringLiteral("encoding failed");
		return res;
	}
	res.ok = true;
	res.seconds = clock.elapsed() / 1000.0;
	res.realtime = (to - from) / 1000.0 / std::max(0.001, res.seconds);
	return res;
}

} // namespace edit
