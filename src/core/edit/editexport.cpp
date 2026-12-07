#include "editexport.h"
#include "editaudio.h"
#include "editrender.h"
#include <QElapsedTimer>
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

QStringList videoEncoderCandidates()
{
#if defined(__APPLE__)
	return {"h264_videotoolbox", "libx264", "h264"};
#elif defined(_WIN32)
	return {"h264_nvenc", "h264_qsv", "h264_amf", "libx264", "h264_mf", "h264"};
#else
	return {"libx264", "h264_nvenc", "h264_vaapi", "h264"};
#endif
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

	bool openVideo(int w, int h, double fps, double mbps, QString *err)
	{
		const AVRational rate = av_d2q(fps, 100000);
		for (const QString &name : videoEncoderCandidates()) {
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
			c->pix_fmt = AV_PIX_FMT_YUV420P;
			if (codec->pix_fmts) {
				bool has420 = false;
				for (const AVPixelFormat *f = codec->pix_fmts; *f != AV_PIX_FMT_NONE; ++f)
					has420 |= *f == AV_PIX_FMT_YUV420P;
				if (!has420)
					c->pix_fmt = codec->pix_fmts[0];
			}
			c->bit_rate = int64_t(mbps * 1e6);
			c->rc_max_rate = int64_t(mbps * 1.5e6);
			c->rc_buffer_size = int(mbps * 2e6);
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
			} else if (name == "h264_nvenc") {
				av_dict_set(&opts, "preset", "p5", 0);
			} else if (name == "h264_videotoolbox") {
				av_dict_set(&opts, "allow_sw", "1", 0);
			}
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
				*err = QStringLiteral("no H.264 encoder");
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

	bool openAudio(QString *err)
	{
		const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
		if (!codec) {
			if (err)
				*err = QStringLiteral("no AAC encoder");
			return false;
		}
		aenc = avcodec_alloc_context3(codec);
		aenc->sample_rate = 48000;
		AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
		av_channel_layout_copy(&aenc->ch_layout, &stereo);
		aenc->sample_fmt = AV_SAMPLE_FMT_FLTP;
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
		aframe->format = AV_SAMPLE_FMT_FLTP;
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
		float *l = reinterpret_cast<float *>(aframe->data[0]);
		float *r = reinterpret_cast<float *>(aframe->data[1]);
		for (int i = 0; i < aframe->nb_samples; ++i) {
			l[i] = interleaved[i * 2];
			r[i] = interleaved[i * 2 + 1];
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
	if (avformat_alloc_output_context2(&enc.fmt, nullptr, "mp4", path.constData()) < 0 || !enc.fmt) {
		res.error = QStringLiteral("cannot create file");
		return res;
	}
	if (!enc.openVideo(w, h, fps, mbps, &res.error) || !enc.openAudio(&res.error))
		return res;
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
