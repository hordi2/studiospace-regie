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
};
