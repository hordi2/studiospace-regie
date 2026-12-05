#pragma once
#include <obs.h>
#include <QString>
#include <vector>

struct EngineSettings {
	uint32_t width = 1920, height = 1080, fps = 60;
	int sources = 4;        // simulated cameras in the test scene
	QString media;          // optional video file looped by every source (decode load)
};

struct EngineStats {
	double activeFps = 0;
	double frameTimeMs = 0;      // average render time of one frame
	uint32_t renderedFrames = 0; // since start
	uint32_t laggedFrames = 0;   // frames the render thread missed
	uint32_t encodeTotal = 0;    // frames given to the video output
	uint32_t encodeSkipped = 0;  // frames the output had to drop
};

// Owns the libobs core: start-up, video/audio reset, modules and the test scene.
class Engine {
public:
	bool start(const EngineSettings &s, QString *error);
	void stop();
	~Engine() { stop(); }

	void setSourceCount(int n);
	int sourceCount() const { return int(m_items.size()); }
	EngineStats stats() const;
	const EngineSettings &settings() const { return m_settings; }
	QString graphicsName() const;
	// Renders the current program into an image file (PNG), outside any window.
	bool snapshot(const QString &path);

private:
	obs_source_t *makeSource(int index);
	void layout();

	EngineSettings m_settings;
	obs_scene_t *m_scene = nullptr;
	std::vector<obs_sceneitem_t *> m_items;
	bool m_started = false;
};
