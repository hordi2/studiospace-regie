#include "editaudio.h"
#include "editrender.h"
#include <algorithm>
#include <cmath>

namespace edit {

namespace {
constexpr double kRate = 48000.0;
// One-pole smoothing coefficient for a time constant in ms.
double coef(double ms) { return std::exp(-1.0 / (kRate * ms / 1000.0)); }

struct Coeffs {
	double b0, b1, b2, a1, a2;
};
// RBJ cookbook filters.
Coeffs shelf(double f, double db, bool high)
{
	const double A = std::pow(10.0, db / 40.0), w = 2 * M_PI * f / kRate, cs = std::cos(w), sn = std::sin(w);
	const double al = sn / 2 * std::sqrt(2.0), sq = 2 * std::sqrt(A) * al;
	double b0, b1, b2, a0, a1, a2;
	if (!high) {
		b0 = A * ((A + 1) - (A - 1) * cs + sq);
		b1 = 2 * A * ((A - 1) - (A + 1) * cs);
		b2 = A * ((A + 1) - (A - 1) * cs - sq);
		a0 = (A + 1) + (A - 1) * cs + sq;
		a1 = -2 * ((A - 1) + (A + 1) * cs);
		a2 = (A + 1) + (A - 1) * cs - sq;
	} else {
		b0 = A * ((A + 1) + (A - 1) * cs + sq);
		b1 = -2 * A * ((A - 1) + (A + 1) * cs);
		b2 = A * ((A + 1) + (A - 1) * cs - sq);
		a0 = (A + 1) - (A - 1) * cs + sq;
		a1 = 2 * ((A - 1) - (A + 1) * cs);
		a2 = (A + 1) - (A - 1) * cs - sq;
	}
	return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}
Coeffs bell(double f, double db, double q)
{
	const double A = std::pow(10.0, db / 40.0), w = 2 * M_PI * f / kRate, al = std::sin(w) / (2 * q), cs = std::cos(w);
	const double a0 = 1 + al / A;
	return {(1 + al * A) / a0, -2 * cs / a0, (1 - al * A) / a0, -2 * cs / a0, (1 - al / A) / a0};
}
Coeffs highPass(double f)
{
	const double w = 2 * M_PI * f / kRate, cs = std::cos(w), al = std::sin(w) / (2 * 0.7071);
	const double a0 = 1 + al;
	return {(1 + cs) / 2 / a0, -(1 + cs) / a0, (1 + cs) / 2 / a0, -2 * cs / a0, (1 - al) / a0};
}
} // namespace

float FxChain::Biquad::run(float x, int ch)
{
	const double y = b0 * x + z1[ch];
	z1[ch] = b1 * x - a1 * y + z2[ch];
	z2[ch] = b2 * x - a2 * y;
	return float(y);
}

void FxChain::design(const AudioFx &fx)
{
	auto set = [](Biquad &b, const Coeffs &c) {
		b.b0 = c.b0, b.b1 = c.b1, b.b2 = c.b2, b.a1 = c.a1, b.a2 = c.a2;
	};
	set(m_hp, highPass(80));
	set(m_low, shelf(100, fx.low, false));
	set(m_mid, bell(std::clamp(fx.midHz, 200.0, 8000.0), fx.mid, 1.0));
	set(m_high, shelf(8000, fx.high, true));
	m_cur = fx;
	m_designed = true;
}

void FxChain::reset()
{
	for (Biquad *b : {&m_hp, &m_low, &m_mid, &m_high})
		for (int c = 0; c < 2; ++c)
			b->z1[c] = b->z2[c] = 0;
	m_gate = 1, m_compEnv = 0;
	m_chunkSum = 0, m_level = 0, m_chunkN = 0;
	m_levels.clear();
	m_levelAt = 0;
}

void FxChain::process(const AudioFx &fx, float *buf, int frames)
{
	if (fx.isNeutral())
		return;
	if (!m_designed || fx.low != m_cur.low || fx.mid != m_cur.mid || fx.high != m_cur.high || fx.midHz != m_cur.midHz)
		design(fx);
	m_cur = fx;
	const bool eqLow = fx.low != 0, eqMid = fx.mid != 0, eqHigh = fx.high != 0;
	// Noise reduction: an expander under the noise floor, which is the
	// quietest 10 ms of the last 3 seconds (the pauses between words).
	const double gateOpen = coef(2), gateClose = coef(90);
	const double thrMul = 2.0 + 6.0 * fx.denoise; // +6..+18 dB over the floor
	const double minGate = dbToGain(-6 - 24 * fx.denoise);
	double want = 1;
	auto gateTarget = [&] {
		double floor = 1;
		for (double v : std::as_const(m_levels))
			floor = std::min(floor, v);
		const double thr = std::max(1e-5, floor) * thrMul;
		want = m_level >= thr ? 1.0 : std::max(minGate, std::pow(m_level / thr, 1.5 + 2 * fx.denoise));
	};
	if (fx.denoise > 0 && !m_levels.isEmpty())
		gateTarget();
	// Compressor: threshold, ratio and make-up from one amount.
	const double cThr = -12 - 18 * fx.comp, cRatio = 2 + 4 * fx.comp;
	const double makeup = dbToGain(-cThr * (1 - 1 / cRatio) * 0.5);
	const double cA = coef(10), cR = coef(150);
	for (int i = 0; i < frames; ++i) {
		float l = buf[i * 2], r = buf[i * 2 + 1];
		if (fx.rumble)
			l = m_hp.run(l, 0), r = m_hp.run(r, 1);
		if (eqLow)
			l = m_low.run(l, 0), r = m_low.run(r, 1);
		if (eqMid)
			l = m_mid.run(l, 0), r = m_mid.run(r, 1);
		if (eqHigh)
			l = m_high.run(l, 0), r = m_high.run(r, 1);
		if (fx.denoise > 0) {
			m_chunkSum += (double(l) * l + double(r) * r) / 2;
			if (++m_chunkN == 480) {
				m_level = std::sqrt(m_chunkSum / m_chunkN);
				m_chunkSum = 0, m_chunkN = 0;
				if (m_levels.size() < 300)
					m_levels.push_back(std::max(1e-6, m_level));
				else
					m_levels[m_levelAt] = std::max(1e-6, m_level);
				m_levelAt = (m_levelAt + 1) % 300;
				gateTarget();
			}
			m_gate = want > m_gate ? gateOpen * m_gate + (1 - gateOpen) * want : gateClose * m_gate + (1 - gateClose) * want;
			l = float(l * m_gate), r = float(r * m_gate);
		}
		if (fx.comp > 0) {
			const double ms = (double(l) * l + double(r) * r) / 2;
			m_compEnv = ms > m_compEnv ? cA * m_compEnv + (1 - cA) * ms : cR * m_compEnv + (1 - cR) * ms;
			const double db = 10 * std::log10(m_compEnv + 1e-12);
			double over = db - cThr, red = 0;
			if (over > 3)
				red = over * (1 - 1 / cRatio);
			else if (over > -3) // soft knee
				red = (1 - 1 / cRatio) * (over + 3) * (over + 3) / 12;
			const double g = dbToGain(-red) * makeup;
			l = float(l * g), r = float(r * g);
		}
		buf[i * 2] = l, buf[i * 2 + 1] = r;
	}
}

// --- Loudness ---------------------------------------------------------------------------------

double LoudnessMeter::k(int stage, int ch, double x)
{
	// K-weighting at 48 kHz (BS.1770-4): a high shelf then a high-pass.
	static const double B[2][3] = {{1.53512485958697, -2.69169618940638, 1.19839281085285}, {1.0, -2.0, 1.0}};
	static const double A[2][2] = {{-1.69065929318241, 0.73248077421585}, {-1.99004745483398, 0.99007225036621}};
	double *z = m_z[stage][ch];
	const double y = B[stage][0] * x + z[0];
	z[0] = B[stage][1] * x - A[stage][0] * y + z[1];
	z[1] = B[stage][2] * x - A[stage][1] * y;
	return y;
}

void LoudnessMeter::add(const float *buf, int frames)
{
	for (int i = 0; i < frames; ++i) {
		double s = 0;
		for (int c = 0; c < 2; ++c) {
			const double x = buf[i * 2 + c];
			m_peak = std::max(m_peak, std::abs(x));
			const double y = k(1, c, k(0, c, x));
			s += y * y;
		}
		m_acc += s;
		if (++m_n == 4800) { // 100 ms
			m_blocks.push_back(m_acc / m_n);
			m_acc = 0, m_n = 0;
		}
	}
}

static double toLufs(double ms) { return ms > 0 ? -0.691 + 10 * std::log10(ms) : -70; }

double LoudnessMeter::momentary() const
{
	if (m_blocks.size() < 4)
		return -70;
	double s = 0;
	for (int i = m_blocks.size() - 4; i < m_blocks.size(); ++i)
		s += m_blocks[i];
	return toLufs(s / 4);
}

double LoudnessMeter::integrated() const
{
	// 400 ms windows every 100 ms, gated at -70 LUFS then 10 LU under their mean.
	QVector<double> w;
	for (int i = 3; i < m_blocks.size(); ++i)
		w.push_back((m_blocks[i - 3] + m_blocks[i - 2] + m_blocks[i - 1] + m_blocks[i]) / 4);
	double sum = 0;
	int n = 0;
	for (double v : w)
		if (toLufs(v) > -70)
			sum += v, ++n;
	if (n == 0)
		return -70;
	const double rel = toLufs(sum / n) - 10;
	sum = 0, n = 0;
	for (double v : w)
		if (toLufs(v) > rel)
			sum += v, ++n;
	return n ? toLufs(sum / n) : -70;
}

double measureLoudness(const Project &src, double *peak, const std::function<bool(double)> &progress)
{
	Project p = src;
	p.master.gainDb = 0;
	AudioMix mix;
	mix.setLimiter(false);
	LoudnessMeter m;
	const qint64 len = p.duration();
	const int block = 4800;
	std::vector<float> buf(block * 2);
	for (qint64 s = 0; s * 1000 / 48000 < len; s += block) {
		mix.mix(p, s * 1000 / 48000, block, buf.data());
		m.add(buf.data(), block);
		if (progress && !progress(double(s * 1000 / 48000) / std::max<qint64>(1, len)))
			break;
	}
	if (peak)
		*peak = m.peak();
	return m.integrated();
}

} // namespace edit
