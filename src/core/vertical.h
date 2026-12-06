#pragma once
#include <obs.h>
#include <QObject>
#include <QString>

class Habillage;

// The vertical 9:16 picture for TikTok, Instagram, Reels and Shorts, made at
// the same time as the 16:9 program. It shows the program cut to 9:16 (the
// team chooses which part with "cadrage"), with the habillage laid out again
// for the tall picture. It has its own video output, so a destination or a
// recording can take the vertical picture while the others take 16:9.
class Vertical : public QObject {
	Q_OBJECT
public:
	// Registers the "program mirror" source (call once after obs_startup).
	static void registerSource();

	// ratioW:ratioH is the picture's shape: 9:16 (default), 1:1 or 4:5.
	Vertical(uint32_t programWidth, uint32_t programHeight, Habillage *habillage, QObject *parent = nullptr,
		 int ratioW = 9, int ratioH = 16);
	// Another shape of the same programme and habillage (square, 4:5…).
	Vertical *sibling(int ratioW, int ratioH, QObject *parent) const;
	~Vertical() override;

	bool enabled() const { return m_view != nullptr; }
	void setEnabled(bool on);

	// 0 = left edge of the program, 0.5 = centre, 1 = right edge.
	double framing() const { return m_framing; }
	void setFraming(double x);

	uint32_t width() const { return m_w; }
	uint32_t height() const { return m_h; }
	video_t *video() const { return m_video; }
	obs_source_t *source() const { return m_scene ? obs_scene_get_source(m_scene) : nullptr; }

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void changed();

private:
	void place();

	uint32_t m_pw, m_ph, m_w, m_h;
	Habillage *m_habillage;
	obs_scene_t *m_scene = nullptr;
	obs_sceneitem_t *m_programItem = nullptr;
	obs_view_t *m_view = nullptr;
	video_t *m_video = nullptr;
	double m_framing = 0.5;
};
