#pragma once
#include <QImage>
#include <QString>
#include <QVector>

struct AVFormatContext;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;
struct SwrContext;

namespace edit {

// Reads the pictures of a video file at any time. Reading forward is cheap
// (it keeps decoding), going back seeks to the previous key frame. The last
// two decoded frames are kept, so a slow motion can blend between them and
// the same frame can be scaled again to another size without decoding.
class VideoReader {
public:
	~VideoReader();
	bool open(const QString &path);
	void close();
	bool isOpen() const { return m_fmt != nullptr; }
	QSize size() const;
	double frameMs() const { return m_frameMs; }
	// The frame shown at `ms`, scaled to w×h (RGB32). With `next` and `frac`,
	// also the following frame and where `ms` falls between the two (0..1).
	QImage frameAt(double ms, int w, int h, QImage *next = nullptr, double *frac = nullptr);

private:
	bool decodeNext();   // one more frame into m_cur (m_prev keeps the old one)
	void seekTo(double ms);
	QImage toImage(AVFrame *f, int w, int h);

	AVFormatContext *m_fmt = nullptr;
	AVCodecContext *m_dec = nullptr;
	AVPacket *m_pkt = nullptr;
	AVFrame *m_cur = nullptr, *m_prev = nullptr, *m_tmp = nullptr;
	SwsContext *m_sws = nullptr;
	int m_stream = -1;
	double m_tb = 0;          // stream time base in ms
	double m_startMs = 0;     // first pts
	double m_curMs = -1, m_prevMs = -1;
	double m_frameMs = 33.3;
	bool m_eof = false;
};

// Reads the sound of a media file as 48 kHz stereo float, from any time and
// at any speed (the pitch follows the speed, as on a tape).
class AudioReader {
public:
	~AudioReader();
	bool open(const QString &path);
	void close();
	bool isOpen() const { return m_fmt != nullptr; }
	// `frames` stereo frames of output, starting at media time `ms`, reading
	// the media `speed` times faster (backwards when reverse). Silence past the end.
	void read(double ms, int frames, double speed, bool reverse, float *out);

private:
	bool fill(); // decode more into m_buf
	void seekTo(double ms);

	AVFormatContext *m_fmt = nullptr;
	AVCodecContext *m_dec = nullptr;
	AVPacket *m_pkt = nullptr;
	AVFrame *m_frame = nullptr;
	SwrContext *m_swr = nullptr;
	int m_stream = -1;
	double m_tb = 0;
	QVector<float> m_buf;   // decoded 48 kHz stereo, starting at m_bufMs
	double m_bufMs = -1;
	bool m_eof = false;
};

} // namespace edit
