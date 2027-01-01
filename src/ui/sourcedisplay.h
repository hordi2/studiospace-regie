#pragma once
#include <obs.h>
#include <QWidget>
#include <atomic>
#include <mutex>

// Native surface where libobs draws either the program (main output) or one
// source (preview, multiview tiles). Fits the image with letterboxing.
//
// Smoothness with many screens: libobs draws every display in the same thread
// as the programme, once per frame. So a source shown in several places (shot
// bar, preview, multiview…) is drawn only once per frame into a shared picture
// at the size of its largest screen, and every screen copies that picture.
// A display that cannot be seen (hidden, minimised, scrolled away, closed
// window) stops drawing until it shows again.
namespace displaydraw {
// For widgets that draw several pictures in one native surface (multiview).
// Call from a libobs draw callback; x, y, w, h in surface pixels from the top
// left. The source keeps its shape inside the box (letterboxing).
void source(obs_source_t *src, uint32_t baseW, uint32_t baseH, int x, int y, int w, int h);
void program(int x, int y, int w, int h);
// Since the start: pictures asked by screens, and source drawings it took.
void counters(uint64_t &asked, uint64_t &drawn);
}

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

	// How many displays draw right now / exist (for the --ecrans-test report).
	static int activeCount();
	static int totalCount();

protected:
	void showEvent(QShowEvent *e) override;
	void hideEvent(QHideEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void createDisplay();
	void syncSize();
	void updateEnabled();
	void watchAncestors();
	void keepInPlace();
	static void draw(void *param, uint32_t cx, uint32_t cy);

	obs_display_t *m_display = nullptr;
	// Read by the libobs graphics thread in draw(): changed under m_srcLock.
	std::mutex m_srcLock;
	obs_weak_source_t *m_source = nullptr;
	std::atomic<bool> m_program{false};
	bool m_enabled = true;
	std::atomic<uint32_t> m_baseW{0}, m_baseH{0};
	QPoint m_placedAt{-1, -1};
	bool m_placePending = false;
};
