#pragma once
#include <obs.h>
#include <QImage>
#include <QString>

struct EngineSettings {
	uint32_t width = 1920, height = 1080, fps = 60;
	QString hdr; // "" (SDR), "hlg" or "pq": 10-bit Rec. 2100 programme
};

struct EngineStats {
	double activeFps = 0;
	double frameTimeMs = 0;      // average render time of one frame
	uint32_t renderedFrames = 0; // since start
	uint32_t laggedFrames = 0;   // frames the render thread missed
	uint32_t encodeTotal = 0;    // frames given to the video output
	uint32_t encodeSkipped = 0;  // frames the output had to drop
};

// Owns the libobs core: start-up, video/audio reset and modules.
class Engine {
public:
	bool start(const EngineSettings &s, QString *error);
	void stop();
	~Engine() { stop(); }

	EngineStats stats() const;
	const EngineSettings &settings() const { return m_settings; }
	QString graphicsName() const;
	// Renders the current program into an image file (PNG), outside any window.
	bool snapshot(const QString &path);
	// The program as an image. clean = without the habillage on top.
	QImage grabProgram(bool clean = false, uint32_t outW = 0, uint32_t outH = 0);
	// Any source drawn at the given size (the vertical picture, a shot…).
	QImage grabSource(obs_source_t *source, uint32_t w, uint32_t h, bool fit = false);

private:
	EngineSettings m_settings;
	bool m_started = false;
};
