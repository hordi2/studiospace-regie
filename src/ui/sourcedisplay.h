#pragma once
#include <obs.h>
#include <QWidget>

// Native surface where libobs draws either the program (main output) or one
// source (preview, multiview tiles). Fits the image with letterboxing.
class SourceDisplay : public QWidget {
	Q_OBJECT
public:
	explicit SourceDisplay(QWidget *parent = nullptr);
	~SourceDisplay() override;
	QPaintEngine *paintEngine() const override { return nullptr; }

	void showProgram();               // main output (channel 0)
	void setSource(obs_source_t *s);  // a given source; nullptr = nothing
	// Canvas of the source when it has none of its own (a scene made for
	// another picture size, like the vertical 9:16 one).
	void setBaseSize(uint32_t w, uint32_t h) { m_baseW = w; m_baseH = h; }

protected:
	void showEvent(QShowEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void createDisplay();
	void syncSize();
	static void draw(void *param, uint32_t cx, uint32_t cy);

	obs_display_t *m_display = nullptr;
	obs_weak_source_t *m_source = nullptr;
	bool m_program = false;
	uint32_t m_baseW = 0, m_baseH = 0;
};
