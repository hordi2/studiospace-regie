#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

// Watches one microphone's peaks and says when it is too low or too loud,
// like the "trop bas" warnings of studio apps.
//  - too loud: a peak at the top of the scale (≥ -1 dBFS), kept 4 s;
//  - too low: someone is there (sound above -55 dB) but over the last 10 s
//    nothing went above -30 dB.
// feed() may run on the audio thread; state() on any thread.
class LevelWatch {
public:
	enum State { Ok = 0, Low = 1, High = 2 };

	void feed(float peakDb)
	{
		using namespace std::chrono;
		const long long now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
		if (!std::isfinite(peakDb))
			peakDb = -100.0f;
		if (m_secStart < 0)
			m_secStart = now;
		while (now - m_secStart >= 1000) { // next second of the window
			m_secStart += 1000;
			m_idx = (m_idx + 1) % kSecs;
			m_secMax[m_idx] = -100.0f;
			m_filled = std::min(m_filled + 1, kSecs);
		}
		m_secMax[m_idx] = std::max(m_secMax[m_idx], peakDb);
		if (peakDb >= -1.0f)
			m_highUntil = now + 4000;
		float top = -100.0f;
		for (float v : m_secMax)
			top = std::max(top, v);
		int st = Ok;
		if (now < m_highUntil)
			st = High;
		else if (m_filled >= 3 && top > -55.0f && top < -30.0f)
			st = Low;
		m_state.store(st);
	}
	State state() const { return State(m_state.load()); }

private:
	static constexpr int kSecs = 10;
	float m_secMax[kSecs] = {-100, -100, -100, -100, -100, -100, -100, -100, -100, -100};
	int m_idx = 0;
	int m_filled = 0;
	long long m_secStart = -1;
	long long m_highUntil = 0;
	std::atomic<int> m_state{Ok};
};
