#include "mediareader.h"
#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace edit {

namespace {
constexpr int kRate = 48000;

bool openCodec(AVFormatContext *fmt, AVMediaType type, int &stream, AVCodecContext *&dec)
{
	stream = av_find_best_stream(fmt, type, -1, -1, nullptr, 0);
	if (stream < 0)
		return false;
	AVStream *st = fmt->streams[stream];
	const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
	if (!codec)
		return false;
	dec = avcodec_alloc_context3(codec);
	avcodec_parameters_to_context(dec, st->codecpar);
	dec->thread_count = 0; // automatic: all cores
	dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
	if (avcodec_open2(dec, codec, nullptr) < 0) {
		avcodec_free_context(&dec);
		return false;
	}
	return true;
}
} // namespace

// --- Video ---------------------------------------------------------------------------

VideoReader::~VideoReader()
{
	close();
}

bool VideoReader::open(const QString &path)
{
	close();
	if (avformat_open_input(&m_fmt, path.toUtf8().constData(), nullptr, nullptr) < 0)
		return false;
	avformat_find_stream_info(m_fmt, nullptr);
	if (!openCodec(m_fmt, AVMEDIA_TYPE_VIDEO, m_stream, m_dec)) {
		close();
		return false;
	}
	AVStream *st = m_fmt->streams[m_stream];
	m_tb = 1000.0 * st->time_base.num / st->time_base.den;
	m_startMs = st->start_time != AV_NOPTS_VALUE ? st->start_time * m_tb : 0;
	const AVRational r = st->avg_frame_rate.num ? st->avg_frame_rate : st->r_frame_rate;
	m_frameMs = r.num ? 1000.0 * r.den / r.num : 33.3;
	m_pkt = av_packet_alloc();
	m_cur = av_frame_alloc();
	m_prev = av_frame_alloc();
	m_tmp = av_frame_alloc();
	return true;
}

void VideoReader::close()
{
	if (m_sws)
		sws_freeContext(m_sws);
	m_sws = nullptr;
	av_frame_free(&m_cur);
	av_frame_free(&m_prev);
	av_frame_free(&m_tmp);
	av_packet_free(&m_pkt);
	avcodec_free_context(&m_dec);
	if (m_fmt)
		avformat_close_input(&m_fmt);
	m_curMs = m_prevMs = -1;
	m_eof = false;
}

QSize VideoReader::size() const
{
	return m_dec ? QSize(m_dec->width, m_dec->height) : QSize();
}

bool VideoReader::decodeNext()
{
	for (;;) {
		const int r = avcodec_receive_frame(m_dec, m_tmp);
		if (r == 0) {
			std::swap(m_prev, m_cur);
			m_prevMs = m_curMs;
			av_frame_unref(m_cur);
			av_frame_move_ref(m_cur, m_tmp);
			const int64_t pts = m_cur->best_effort_timestamp != AV_NOPTS_VALUE ? m_cur->best_effort_timestamp : m_cur->pts;
			m_curMs = pts != AV_NOPTS_VALUE ? pts * m_tb - m_startMs : m_prevMs + m_frameMs;
			return true;
		}
		if (r == AVERROR_EOF || m_eof && r == AVERROR(EAGAIN))
			return false;
		// Needs more input.
		int rd;
		while ((rd = av_read_frame(m_fmt, m_pkt)) >= 0 && m_pkt->stream_index != m_stream)
			av_packet_unref(m_pkt);
		if (rd < 0) {
			m_eof = true;
			avcodec_send_packet(m_dec, nullptr);
		} else {
			avcodec_send_packet(m_dec, m_pkt);
			av_packet_unref(m_pkt);
		}
	}
}

void VideoReader::seekTo(double ms)
{
	const int64_t ts = int64_t((ms + m_startMs) / m_tb);
	av_seek_frame(m_fmt, m_stream, ts, AVSEEK_FLAG_BACKWARD);
	avcodec_flush_buffers(m_dec);
	m_eof = false;
	m_curMs = m_prevMs = -1;
	av_frame_unref(m_cur);
	av_frame_unref(m_prev);
}

QImage VideoReader::toImage(AVFrame *f, int w, int h)
{
	if (!f || !f->data[0] || w <= 0 || h <= 0)
		return {};
	m_sws = sws_getCachedContext(m_sws, f->width, f->height, AVPixelFormat(f->format), w, h, AV_PIX_FMT_BGRA,
				     (w < f->width / 2) ? SWS_AREA : SWS_BICUBIC, nullptr, nullptr, nullptr);
	if (!m_sws)
		return {};
	QImage img(w, h, QImage::Format_RGB32);
	uint8_t *dst[4] = {img.bits(), nullptr, nullptr, nullptr};
	int stride[4] = {int(img.bytesPerLine()), 0, 0, 0};
	sws_scale(m_sws, f->data, f->linesize, 0, f->height, dst, stride);
	return img;
}

QImage VideoReader::frameAt(double ms, int w, int h, QImage *next, double *frac)
{
	if (!m_fmt)
		return {};
	ms = std::max(0.0, ms);
	// Far behind or far ahead: seek. Otherwise decode forward.
	if (m_curMs < 0 || ms < m_curMs - m_frameMs * 0.5 && ms < m_prevMs || ms > m_curMs + 2500)
		seekTo(ms);
	if (m_curMs < 0 && !decodeNext())
		return {};
	while (m_curMs + m_frameMs * 0.5 <= ms) {
		if (!decodeNext())
			break;
	}
	// m_cur is now the first frame at/after ms (or the last one); m_prev before it.
	AVFrame *show = m_cur;
	double showMs = m_curMs;
	if (m_prevMs >= 0 && m_curMs > ms + m_frameMs * 0.5) {
		show = m_prev;
		showMs = m_prevMs;
	}
	QImage img = toImage(show, w, h);
	if (next) {
		AVFrame *after = show == m_prev ? m_cur : nullptr;
		double afterMs = m_curMs;
		if (!after) {
			// Decode one more for blending (we stay positioned for the next request).
			if (decodeNext()) {
				after = m_cur;
				afterMs = m_curMs;
				show = m_prev;
			}
		}
		if (after && afterMs > showMs) {
			*next = toImage(after, w, h);
			if (frac)
				*frac = std::clamp((ms - showMs) / (afterMs - showMs), 0.0, 1.0);
		} else {
			*next = QImage();
			if (frac)
				*frac = 0;
		}
	}
	return img;
}

// --- Audio ---------------------------------------------------------------------------

AudioReader::~AudioReader()
{
	close();
}

bool AudioReader::open(const QString &path)
{
	close();
	if (avformat_open_input(&m_fmt, path.toUtf8().constData(), nullptr, nullptr) < 0)
		return false;
	avformat_find_stream_info(m_fmt, nullptr);
	if (!openCodec(m_fmt, AVMEDIA_TYPE_AUDIO, m_stream, m_dec)) {
		close();
		return false;
	}
	AVStream *st = m_fmt->streams[m_stream];
	m_tb = 1000.0 * st->time_base.num / st->time_base.den;
	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	AVChannelLayout inLayout;
	if (m_dec->ch_layout.nb_channels > 0)
		av_channel_layout_copy(&inLayout, &m_dec->ch_layout);
	else
		av_channel_layout_default(&inLayout, 2);
	swr_alloc_set_opts2(&m_swr, &stereo, AV_SAMPLE_FMT_FLT, kRate, &inLayout, m_dec->sample_fmt, m_dec->sample_rate, 0,
			    nullptr);
	av_channel_layout_uninit(&inLayout);
	if (!m_swr || swr_init(m_swr) < 0) {
		close();
		return false;
	}
	m_pkt = av_packet_alloc();
	m_frame = av_frame_alloc();
	return true;
}

void AudioReader::close()
{
	swr_free(&m_swr);
	av_frame_free(&m_frame);
	av_packet_free(&m_pkt);
	avcodec_free_context(&m_dec);
	if (m_fmt)
		avformat_close_input(&m_fmt);
	m_buf.clear();
	m_bufMs = -1;
	m_eof = false;
}

void AudioReader::seekTo(double ms)
{
	const double back = std::max(0.0, ms - 200);
	av_seek_frame(m_fmt, m_stream, int64_t(back / m_tb), AVSEEK_FLAG_BACKWARD);
	avcodec_flush_buffers(m_dec);
	swr_init(m_swr);
	m_buf.clear();
	m_bufMs = -1;
	m_eof = false;
}

bool AudioReader::fill()
{
	for (;;) {
		const int r = avcodec_receive_frame(m_dec, m_frame);
		if (r == 0) {
			if (m_bufMs < 0) {
				const int64_t pts = m_frame->best_effort_timestamp;
				m_bufMs = pts != AV_NOPTS_VALUE ? pts * m_tb : 0;
			}
			const int outMax = swr_get_out_samples(m_swr, m_frame->nb_samples);
			const int old = m_buf.size();
			m_buf.resize(old + outMax * 2);
			uint8_t *dst = reinterpret_cast<uint8_t *>(m_buf.data() + old);
			const int got = swr_convert(m_swr, &dst, outMax, const_cast<const uint8_t **>(m_frame->extended_data),
						    m_frame->nb_samples);
			m_buf.resize(old + std::max(0, got) * 2);
			av_frame_unref(m_frame);
			return true;
		}
		if (r == AVERROR_EOF || m_eof && r == AVERROR(EAGAIN))
			return false;
		int rd;
		while ((rd = av_read_frame(m_fmt, m_pkt)) >= 0 && m_pkt->stream_index != m_stream)
			av_packet_unref(m_pkt);
		if (rd < 0) {
			m_eof = true;
			avcodec_send_packet(m_dec, nullptr);
		} else {
			avcodec_send_packet(m_dec, m_pkt);
			av_packet_unref(m_pkt);
		}
	}
}

void AudioReader::read(double ms, int frames, double speed, bool reverse, float *out)
{
	std::memset(out, 0, sizeof(float) * frames * 2);
	if (!m_fmt || frames <= 0)
		return;
	speed = std::max(0.05, speed);
	const double span = frames * speed * 1000.0 / kRate; // media ms covered
	const double lo = reverse ? ms - span : ms;
	const double hi = reverse ? ms : ms + span;
	auto bufEnd = [&] { return m_bufMs + (m_buf.size() / 2) * 1000.0 / kRate; };
	if (m_bufMs < 0 || lo < m_bufMs - 1 || lo > bufEnd() + 1500)
		seekTo(lo);
	while ((m_bufMs < 0 || bufEnd() < hi + 5) && fill()) {
	}
	if (m_bufMs < 0)
		return;
	const int n = m_buf.size() / 2;
	for (int i = 0; i < frames; ++i) {
		const double t = reverse ? ms - i * speed * 1000.0 / kRate : ms + i * speed * 1000.0 / kRate;
		const double pos = (t - m_bufMs) * kRate / 1000.0;
		const int i0 = int(std::floor(pos));
		if (i0 < 0 || i0 + 1 >= n)
			continue;
		const float f = float(pos - i0);
		out[i * 2] = m_buf[i0 * 2] * (1 - f) + m_buf[i0 * 2 + 2] * f;
		out[i * 2 + 1] = m_buf[i0 * 2 + 1] * (1 - f) + m_buf[i0 * 2 + 3] * f;
	}
	// Drop what is well behind (keeps memory small on long files).
	if (!reverse) {
		const int keepFrom = int((lo - 300 - m_bufMs) * kRate / 1000.0);
		if (keepFrom > kRate) {
			m_buf.remove(0, keepFrom * 2);
			m_bufMs += keepFrom * 1000.0 / kRate;
		}
	}
}

} // namespace edit
