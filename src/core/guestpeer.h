#pragma once
#include <obs.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rtc {
class PeerConnection;
class Track;
struct IceServer;
}
struct AVCodecContext;
struct AVFrame;
struct AVPacket;

// Where the picture and the voice of one remote guest go: the guest's video
// source (a shot) and its audio source (a strip of the console). Weak
// references, so a removed shot or strip simply stops receiving.
struct GuestSink {
	std::mutex lock;
	obs_weak_source_t *video = nullptr;
	obs_weak_source_t *audio = nullptr;
	~GuestSink();
	void setVideo(obs_source_t *s);
	void setAudio(obs_source_t *s);
	obs_source_t *getVideo();
	obs_source_t *getAudio();

	// The guest's voice, kept a moment for the other guests' return
	// (each guest hears the studio and the other guests, never himself).
	std::mutex voiceLock;
	std::vector<float> voice; // interleaved stereo, 48 kHz
	void pushVoice(const float *left, const float *right, size_t frames);
	// Takes `frames` (zeros where nothing came in time) into out[2*frames].
	void takeVoice(float *out, size_t frames);
};

// One WebRTC call with a guest's browser.
//
// The régie makes the offer: it receives the guest's camera (H.264) and
// microphone (Opus), and sends back the "retour" (everything but the guests,
// in Opus) so the guest hears the studio. ICE is not trickled: the offer and
// the answer carry every candidate, which keeps the relay to two messages.
class GuestPeer {
public:
	enum State { Connecting, Connected, Failed, Closed };
	struct Events {
		std::function<void(const std::string &sdp)> offerReady; // from a libdatachannel thread
		std::function<void(State)> stateChanged;                // idem
	};

	GuestPeer(const std::vector<rtc::IceServer> &ice, std::shared_ptr<GuestSink> sink, Events events,
		  unsigned maxBitrate = 4000000);
	~GuestPeer();

	void start();                               // creates the offer
	bool setAnswer(const std::string &sdp);
	void close();

	// Return audio: planar float, 48 kHz, stereo (audio thread).
	void sendAudio(const float *left, const float *right, size_t frames);

	// Statistics for the régie (bytes and decoded frames since start).
	uint64_t videoBytes() const { return m_videoBytes; }
	int videoWidth() const { return m_width; }
	int videoHeight() const { return m_height; }

	// Parsing helpers, public for the tests.
	static bool appendH264Payload(const uint8_t *p, size_t n, std::vector<uint8_t> &out);

private:
	void onVideoRtp(const uint8_t *p, size_t n);
	void onAudioRtp(const uint8_t *p, size_t n);
	void decodeVideo(const std::vector<uint8_t> &annexB);
	void requestKeyframe();
	void openCodecs();

	std::shared_ptr<GuestSink> m_sink;
	Events m_events;
	std::shared_ptr<rtc::PeerConnection> m_pc;
	std::shared_ptr<rtc::Track> m_video, m_audio;

	// Video reassembly: packets of the current picture, by sequence number.
	std::mutex m_videoLock;
	uint32_t m_curTs = 0;
	bool m_haveTs = false;
	std::map<int, std::vector<uint8_t>> m_pending; // by sequence, relative to m_firstSeq
	uint16_t m_firstSeq = 0;
	int64_t m_lastPliNs = 0;
	bool m_needKeyframe = true;
	AVCodecContext *m_vdec = nullptr;
	AVFrame *m_vframe = nullptr;
	AVPacket *m_vpkt = nullptr;
	int m_width = 0, m_height = 0;
	uint64_t m_videoBytes = 0;

	// Audio in.
	std::mutex m_audioLock;
	AVCodecContext *m_adec = nullptr;
	AVFrame *m_aframe = nullptr;
	AVPacket *m_apkt = nullptr;

	// Audio out (retour).
	std::mutex m_retLock;
	AVCodecContext *m_aenc = nullptr;
	std::vector<float> m_retBuf; // interleaved stereo waiting for a 20 ms frame
	uint16_t m_retSeq = 0;
	uint32_t m_retTs = 0;
	uint32_t m_retSsrc = 0;
	bool m_connected = false;
	unsigned m_maxBitrate;
};
