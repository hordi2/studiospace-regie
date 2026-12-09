#pragma once
#include "editproject.h"
#include <functional>

namespace edit {

// Sound processing for the editor (DaVinci's Fairlight, simply): EQ,
// rumble cut, noise reduction (an expander that lowers the background
// between words), compressor. One chain per clip or track keeps its state
// from block to block. 48 kHz stereo interleaved.
class FxChain {
public:
	void process(const AudioFx &fx, float *buf, int frames);
	void reset();

private:
	struct Biquad {
		double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
		double z1[2] = {0, 0}, z2[2] = {0, 0};
		float run(float x, int ch);
	};
	void design(const AudioFx &fx);
	AudioFx m_cur;
	bool m_designed = false;
	Biquad m_hp, m_low, m_mid, m_high;
	double m_gate = 1, m_compEnv = 0;
	// Noise reduction: level of each 10 ms over the last 3 s; the quietest is the noise.
	double m_chunkSum = 0, m_level = 0;
	int m_chunkN = 0;
	QVector<double> m_levels;
	int m_levelAt = 0;
};

// Loudness as streaming services measure it (ITU BS.1770: K-weighted,
// gated), in LUFS. Feed blocks, read the result.
class LoudnessMeter {
public:
	void add(const float *buf, int frames);
	double integrated() const; // -70 when silent
	double peak() const { return m_peak; } // sample peak, linear
	double momentary() const;  // last 400 ms

private:
	double k(int stage, int ch, double x);
	double m_z[2][2][2] = {};
	QVector<double> m_blocks;  // mean square of each 100 ms step
	double m_acc = 0;
	int m_n = 0;
	double m_peak = 0;
};

// Measures the whole timeline's loudness (master gain left out). Returns
// LUFS; peak (linear) if asked. progress(0..1) returns false to stop.
double measureLoudness(const Project &p, double *peak = nullptr, const std::function<bool(double)> &progress = {});

inline double dbToGain(double db) { return std::pow(10.0, db / 20.0); }

} // namespace edit
