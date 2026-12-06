#include "guestpeer.h"
#include <rtc/rtc.hpp>
#include <util/platform.h>
#include <algorithm>
#include <cstring>
#include <random>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

namespace {
constexpr int kVideoPt = 102;
constexpr int kAudioPt = 111;

struct Rtp {
	bool marker;
	int pt;
	uint16_t seq;
	uint32_t ts;
	uint32_t ssrc;
	const uint8_t *payload;
	size_t size;
};

bool parseRtp(const uint8_t *p, size_t n, Rtp &r)
{
	if (n < 12 || (p[0] >> 6) != 2)
		return false;
	if (p[1] >= 192 && p[1] <= 223) // RTCP (RFC 5761)
		return false;
	size_t hdr = 12 + 4 * size_t(p[0] & 0x0F);
	if (p[0] & 0x10) {
		if (n < hdr + 4)
			return false;
		hdr += 4 + 4 * size_t((p[hdr + 2] << 8) | p[hdr + 3]);
	}
	size_t pad = (p[0] & 0x20) ? p[n - 1] : 0;
	if (n < hdr + pad)
		return false;
	r.marker = p[1] & 0x80;
	r.pt = p[1] & 0x7F;
	r.seq = uint16_t((p[2] << 8) | p[3]);
	r.ts = (uint32_t(p[4]) << 24) | (uint32_t(p[5]) << 16) | (uint32_t(p[6]) << 8) | p[7];
	r.ssrc = (uint32_t(p[8]) << 24) | (uint32_t(p[9]) << 16) | (uint32_t(p[10]) << 8) | p[11];
	r.payload = p + hdr;
	r.size = n - hdr - pad;
	return true;
}

const uint8_t kStart[4] = {0, 0, 0, 1};
} // namespace

// ---------------------------------------------------------------------------

GuestSink::~GuestSink()
{
	obs_weak_source_release(video);
	obs_weak_source_release(audio);
}

void GuestSink::setVideo(obs_source_t *s)
{
	std::lock_guard<std::mutex> g(lock);
	obs_weak_source_release(video);
	video = s ? obs_source_get_weak_source(s) : nullptr;
}

void GuestSink::setAudio(obs_source_t *s)
{
	std::lock_guard<std::mutex> g(lock);
	obs_weak_source_release(audio);
	audio = s ? obs_source_get_weak_source(s) : nullptr;
}

obs_source_t *GuestSink::getVideo()
{
	std::lock_guard<std::mutex> g(lock);
	return video ? obs_weak_source_get_source(video) : nullptr;
}

obs_source_t *GuestSink::getAudio()
{
	std::lock_guard<std::mutex> g(lock);
	return audio ? obs_weak_source_get_source(audio) : nullptr;
}

// ---------------------------------------------------------------------------

GuestPeer::GuestPeer(const std::vector<rtc::IceServer> &ice, std::shared_ptr<GuestSink> sink, Events events,
		     unsigned maxBitrate)
	: m_sink(std::move(sink)), m_events(std::move(events)), m_maxBitrate(maxBitrate)
{
	std::random_device rd;
	m_retSsrc = rd() | 1u;
	m_retSeq = uint16_t(rd());
	m_retTs = rd();
	openCodecs();

	rtc::Configuration cfg;
	cfg.iceServers = ice;
	m_pc = std::make_shared<rtc::PeerConnection>(cfg);

	rtc::Description::Video v("video", rtc::Description::Direction::RecvOnly);
	// Level 5.2 so phones may send 1080p and 4K (the default 3.1 caps at 720p).
	v.addH264Codec(kVideoPt, std::string("level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e034"));
	m_video = m_pc->addTrack(v);
	m_video->setMediaHandler(std::make_shared<rtc::RtcpReceivingSession>());
	m_video->onMessage(
		[this](rtc::binary b) { onVideoRtp(reinterpret_cast<const uint8_t *>(b.data()), b.size()); },
		[](rtc::string) {});

	rtc::Description::Audio a("audio", rtc::Description::Direction::SendRecv);
	a.addOpusCodec(kAudioPt);
	a.addSSRC(m_retSsrc, std::string("studiospace"), std::string("studiospace"), std::string("retour"));
	m_audio = m_pc->addTrack(a);
	m_audio->onMessage(
		[this](rtc::binary b) { onAudioRtp(reinterpret_cast<const uint8_t *>(b.data()), b.size()); },
		[](rtc::string) {});

	m_pc->onGatheringStateChange([this](rtc::PeerConnection::GatheringState s) {
		if (s != rtc::PeerConnection::GatheringState::Complete)
			return;
		if (auto d = m_pc->localDescription(); d && m_events.offerReady)
			m_events.offerReady(std::string(*d));
	});
	m_pc->onStateChange([this](rtc::PeerConnection::State s) {
		State st = Connecting;
		switch (s) {
		case rtc::PeerConnection::State::Connected:
			st = Connected;
			break;
		case rtc::PeerConnection::State::Failed:
		case rtc::PeerConnection::State::Disconnected:
			st = Failed;
			break;
		case rtc::PeerConnection::State::Closed:
			st = Closed;
			break;
		default:
			break;
		}
		{
			std::lock_guard<std::mutex> g(m_retLock);
			m_connected = st == Connected;
		}
		if (st == Connected) {
			try {
				m_video->requestBitrate(m_maxBitrate);
			} catch (...) {
			}
			requestKeyframe();
		}
		if (m_events.stateChanged)
			m_events.stateChanged(st);
	});
}

GuestPeer::~GuestPeer()
{
	close();
	avcodec_free_context(&m_vdec);
	avcodec_free_context(&m_adec);
	avcodec_free_context(&m_aenc);
	av_frame_free(&m_vframe);
	av_frame_free(&m_aframe);
	av_packet_free(&m_vpkt);
	av_packet_free(&m_apkt);
}

void GuestPeer::openCodecs()
{
	if (const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264)) {
		m_vdec = avcodec_alloc_context3(c);
		m_vdec->flags |= AV_CODEC_FLAG_LOW_DELAY;
		m_vdec->thread_count = 4;
		m_vdec->thread_type = FF_THREAD_SLICE;
		if (avcodec_open2(m_vdec, c, nullptr) < 0)
			avcodec_free_context(&m_vdec);
	}
	if (const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_OPUS)) {
		m_adec = avcodec_alloc_context3(c);
		m_adec->sample_rate = 48000;
		av_channel_layout_default(&m_adec->ch_layout, 2);
		if (avcodec_open2(m_adec, c, nullptr) < 0)
			avcodec_free_context(&m_adec);
	}
	const AVCodec *enc = avcodec_find_encoder_by_name("libopus");
	if (!enc)
		enc = avcodec_find_encoder(AV_CODEC_ID_OPUS);
	if (enc) {
		for (AVSampleFormat fmt : {AV_SAMPLE_FMT_FLT, AV_SAMPLE_FMT_FLTP}) {
			m_aenc = avcodec_alloc_context3(enc);
			m_aenc->sample_rate = 48000;
			m_aenc->sample_fmt = fmt;
			m_aenc->bit_rate = 64000;
			m_aenc->time_base = AVRational{1, 48000};
			m_aenc->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
			av_channel_layout_default(&m_aenc->ch_layout, 2);
			if (avcodec_open2(m_aenc, enc, nullptr) >= 0)
				break;
			avcodec_free_context(&m_aenc);
		}
	}
	m_vframe = av_frame_alloc();
	m_aframe = av_frame_alloc();
	m_vpkt = av_packet_alloc();
	m_apkt = av_packet_alloc();
}

void GuestPeer::start()
{
	m_pc->setLocalDescription(rtc::Description::Type::Offer);
}

bool GuestPeer::setAnswer(const std::string &sdp)
{
	try {
		m_pc->setRemoteDescription(rtc::Description(sdp, "answer"));
		return true;
	} catch (const std::exception &e) {
		blog(LOG_WARNING, "[invités] réponse refusée : %s", e.what());
		return false;
	}
}

void GuestPeer::close()
{
	if (!m_pc)
		return;
	m_pc->resetCallbacks();
	if (m_video)
		m_video->resetCallbacks();
	if (m_audio)
		m_audio->resetCallbacks();
	try {
		m_pc->close();
	} catch (...) {
	}
	{
		std::lock_guard<std::mutex> g(m_retLock);
		m_connected = false;
	}
	m_video.reset();
	m_audio.reset();
	m_pc.reset();
}

// --- Video in --------------------------------------------------------------

bool GuestPeer::appendH264Payload(const uint8_t *p, size_t n, std::vector<uint8_t> &out)
{
	if (n < 1)
		return false;
	const int type = p[0] & 0x1F;
	if (type >= 1 && type <= 23) {
		out.insert(out.end(), kStart, kStart + 4);
		out.insert(out.end(), p, p + n);
		return true;
	}
	if (type == 24) { // STAP-A
		size_t i = 1;
		while (i + 2 <= n) {
			const size_t len = (size_t(p[i]) << 8) | p[i + 1];
			i += 2;
			if (len == 0 || i + len > n)
				return false;
			out.insert(out.end(), kStart, kStart + 4);
			out.insert(out.end(), p + i, p + i + len);
			i += len;
		}
		return true;
	}
	if (type == 28) { // FU-A
		if (n < 2)
			return false;
		if (p[1] & 0x80) {
			out.insert(out.end(), kStart, kStart + 4);
			out.push_back(uint8_t((p[0] & 0xE0) | (p[1] & 0x1F)));
		}
		out.insert(out.end(), p + 2, p + n);
		return true;
	}
	return false;
}

void GuestPeer::onVideoRtp(const uint8_t *p, size_t n)
{
	Rtp r;
	if (!parseRtp(p, n, r) || r.pt != kVideoPt)
		return;
	std::vector<uint8_t> picture;
	bool complete = false, broken = false;
	{
		std::lock_guard<std::mutex> g(m_videoLock);
		m_videoBytes += n;
		if (!m_haveTs || r.ts != m_curTs) {
			if (m_haveTs && !m_pending.empty())
				broken = true; // last packet of the previous picture was lost
			m_pending.clear();
			m_curTs = r.ts;
			m_haveTs = true;
			m_firstSeq = r.seq;
		}
		const int key = int(int16_t(uint16_t(r.seq - m_firstSeq)));
		m_pending[key].assign(r.payload, r.payload + r.size);
		if (r.marker) {
			const int first = m_pending.begin()->first;
			const int last = m_pending.rbegin()->first;
			if (last - first + 1 == int(m_pending.size())) {
				for (auto &kv : m_pending)
					if (!appendH264Payload(kv.second.data(), kv.second.size(), picture))
						broken = true;
				complete = !broken;
			} else {
				broken = true;
			}
			m_pending.clear();
			m_haveTs = false;
		}
	}
	if (broken) {
		m_needKeyframe = true;
		requestKeyframe();
	}
	if (complete)
		decodeVideo(picture);
}

void GuestPeer::requestKeyframe()
{
	const int64_t now = int64_t(os_gettime_ns());
	if (now - m_lastPliNs < 500000000LL || !m_video)
		return;
	m_lastPliNs = now;
	try {
		m_video->requestKeyframe();
	} catch (...) {
	}
}

void GuestPeer::decodeVideo(const std::vector<uint8_t> &data)
{
	if (!m_vdec)
		return;
	if (m_needKeyframe) {
		bool key = false;
		for (size_t i = 0; i + 4 < data.size(); ++i)
			if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
				const int t = data[i + 3] & 0x1F;
				if (t == 5 || t == 7)
					key = true;
			}
		if (!key) {
			requestKeyframe();
			return;
		}
		m_needKeyframe = false;
	}
	m_vpkt->data = const_cast<uint8_t *>(data.data());
	m_vpkt->size = int(data.size());
	if (avcodec_send_packet(m_vdec, m_vpkt) < 0) {
		m_needKeyframe = true;
		requestKeyframe();
		return;
	}
	while (avcodec_receive_frame(m_vdec, m_vframe) == 0) {
		AVFrame *f = m_vframe;
		if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) {
			av_frame_unref(f);
			continue;
		}
		m_width = f->width;
		m_height = f->height;
		if (obs_source_t *src = m_sink->getVideo()) {
			obs_source_frame of = {};
			of.format = VIDEO_FORMAT_I420;
			of.width = uint32_t(f->width);
			of.height = uint32_t(f->height);
			for (int i = 0; i < 3; ++i) {
				of.data[i] = f->data[i];
				of.linesize[i] = uint32_t(f->linesize[i]);
			}
			const bool full = f->format == AV_PIX_FMT_YUVJ420P || f->color_range == AVCOL_RANGE_JPEG;
			of.full_range = full;
			video_format_get_parameters(f->colorspace == AVCOL_SPC_BT709 ? VIDEO_CS_709 : VIDEO_CS_601,
						    full ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL, of.color_matrix,
						    of.color_range_min, of.color_range_max);
			of.timestamp = os_gettime_ns();
			obs_source_output_video(src, &of);
			obs_source_release(src);
		}
		av_frame_unref(f);
	}
}

// --- Audio in --------------------------------------------------------------

void GuestPeer::onAudioRtp(const uint8_t *p, size_t n)
{
	Rtp r;
	if (!parseRtp(p, n, r) || r.pt != kAudioPt || !r.size)
		return;
	std::lock_guard<std::mutex> g(m_audioLock);
	if (!m_adec)
		return;
	m_apkt->data = const_cast<uint8_t *>(r.payload);
	m_apkt->size = int(r.size);
	if (avcodec_send_packet(m_adec, m_apkt) < 0)
		return;
	while (avcodec_receive_frame(m_adec, m_aframe) == 0) {
		AVFrame *f = m_aframe;
		if (f->format == AV_SAMPLE_FMT_FLTP) {
			if (obs_source_t *src = m_sink->getAudio()) {
				obs_source_audio a = {};
				const int ch = f->ch_layout.nb_channels;
				a.data[0] = f->data[0];
				a.data[1] = ch > 1 ? f->data[1] : nullptr;
				a.frames = uint32_t(f->nb_samples);
				a.speakers = ch > 1 ? SPEAKERS_STEREO : SPEAKERS_MONO;
				a.format = AUDIO_FORMAT_FLOAT_PLANAR;
				a.samples_per_sec = uint32_t(f->sample_rate);
				a.timestamp = os_gettime_ns();
				obs_source_output_audio(src, &a);
				if (f->sample_rate == 48000)
					m_sink->pushVoice(reinterpret_cast<const float *>(f->data[0]),
							  reinterpret_cast<const float *>(ch > 1 ? f->data[1] : f->data[0]),
							  size_t(f->nb_samples));
				obs_source_release(src);
			}
		}
		av_frame_unref(f);
	}
}

// --- Audio out (retour) ----------------------------------------------------

void GuestSink::pushVoice(const float *left, const float *right, size_t frames)
{
	std::lock_guard<std::mutex> g(voiceLock);
	const size_t old = voice.size();
	voice.resize(old + frames * 2);
	for (size_t i = 0; i < frames; ++i) {
		voice[old + 2 * i] = left[i];
		voice[old + 2 * i + 1] = right[i];
	}
	// More than 200 ms waiting: the network sent a burst, drop the oldest so
	// the delay does not grow.
	const size_t maxSamples = 48000 / 5 * 2;
	if (voice.size() > maxSamples)
		voice.erase(voice.begin(), voice.begin() + long(voice.size() - maxSamples));
}

void GuestSink::takeVoice(float *out, size_t frames)
{
	std::lock_guard<std::mutex> g(voiceLock);
	const size_t n = std::min(voice.size(), frames * 2);
	std::copy(voice.begin(), voice.begin() + long(n), out);
	std::fill(out + n, out + frames * 2, 0.0f);
	voice.erase(voice.begin(), voice.begin() + long(n));
}

void GuestPeer::sendAudio(const float *left, const float *right, size_t frames)
{
	std::lock_guard<std::mutex> g(m_retLock);
	if (!m_connected || !m_aenc || !m_audio)
		return;
	const size_t old = m_retBuf.size();
	m_retBuf.resize(old + frames * 2);
	for (size_t i = 0; i < frames; ++i) {
		m_retBuf[old + 2 * i] = left ? left[i] : 0.0f;
		m_retBuf[old + 2 * i + 1] = right ? right[i] : (left ? left[i] : 0.0f);
	}
	const size_t fs = size_t(m_aenc->frame_size > 0 ? m_aenc->frame_size : 960);
	while (m_retBuf.size() >= fs * 2) {
		AVFrame *f = av_frame_alloc();
		f->nb_samples = int(fs);
		f->format = m_aenc->sample_fmt;
		f->sample_rate = 48000;
		av_channel_layout_copy(&f->ch_layout, &m_aenc->ch_layout);
		if (av_frame_get_buffer(f, 0) == 0) {
			if (m_aenc->sample_fmt == AV_SAMPLE_FMT_FLT) {
				std::memcpy(f->data[0], m_retBuf.data(), fs * 2 * sizeof(float));
			} else {
				auto *l = reinterpret_cast<float *>(f->data[0]);
				auto *r = reinterpret_cast<float *>(f->data[1]);
				for (size_t i = 0; i < fs; ++i) {
					l[i] = m_retBuf[2 * i];
					r[i] = m_retBuf[2 * i + 1];
				}
			}
			if (avcodec_send_frame(m_aenc, f) == 0) {
				AVPacket *pkt = av_packet_alloc();
				while (avcodec_receive_packet(m_aenc, pkt) == 0) {
					std::vector<std::byte> rtp(12 + size_t(pkt->size));
					auto *h = reinterpret_cast<uint8_t *>(rtp.data());
					h[0] = 0x80;
					h[1] = kAudioPt;
					h[2] = uint8_t(m_retSeq >> 8);
					h[3] = uint8_t(m_retSeq);
					for (int i = 0; i < 4; ++i) {
						h[4 + i] = uint8_t(m_retTs >> (24 - 8 * i));
						h[8 + i] = uint8_t(m_retSsrc >> (24 - 8 * i));
					}
					std::memcpy(h + 12, pkt->data, size_t(pkt->size));
					++m_retSeq;
					m_retTs += uint32_t(pkt->duration > 0 ? pkt->duration : int64_t(fs));
					try {
						m_audio->send(std::move(rtp));
					} catch (...) {
					}
					av_packet_unref(pkt);
				}
				av_packet_free(&pkt);
			}
		}
		av_frame_free(&f);
		m_retBuf.erase(m_retBuf.begin(), m_retBuf.begin() + std::ptrdiff_t(fs * 2));
	}
}
