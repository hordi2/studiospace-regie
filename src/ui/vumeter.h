#pragma once
#include <obs.h>
#include <QWidget>
#include <atomic>
#include "core/levelwatch.h"

// Vertical audio meter. The filled part blends green (bottom) into yellow
// (top of the level): the only gradient of the StudioSpace interface.
class VuMeter : public QWidget {
	Q_OBJECT
public:
	explicit VuMeter(QWidget *parent = nullptr);
	~VuMeter() override;
	void attach(obs_source_t *source); // listens to a source's audio; nullptr = silent
	void setLevelDb(float db) { m_peakDb = db; } // for levels computed elsewhere (master)
	QSize sizeHint() const override { return {14, 200}; }
	float level() const { return m_shown; } // 0..1 as drawn
	LevelWatch::State alert() const { return m_watch.state(); }

signals:
	void alertChanged(int state); // LevelWatch::State

protected:
	void paintEvent(QPaintEvent *) override;
	void timerEvent(QTimerEvent *) override;

private:
	static void onLevels(void *data, const float magnitude[MAX_AUDIO_CHANNELS],
			     const float peak[MAX_AUDIO_CHANNELS], const float inputPeak[MAX_AUDIO_CHANNELS]);
	obs_volmeter_t *m_meter = nullptr;
	std::atomic<float> m_peakDb{-100.0f};
	float m_shown = 0.0f; // 0..1, smoothed for display
	float m_hold = 0.0f;  // peak-hold marker, 0..1
	int m_holdFrames = 0;
	LevelWatch m_watch;
	int m_lastAlert = 0;
	bool m_watching = false;
};
