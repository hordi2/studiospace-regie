#pragma once
#include <obs.h>
#include <QWidget>

// Native surface libobs draws the program into (the big preview of the régie).
class PreviewWidget : public QWidget {
	Q_OBJECT
public:
	explicit PreviewWidget(QWidget *parent = nullptr);
	~PreviewWidget() override;
	QPaintEngine *paintEngine() const override { return nullptr; }

protected:
	void showEvent(QShowEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void createDisplay();
	void syncSize();
	static void draw(void *param, uint32_t cx, uint32_t cy);
	obs_display_t *m_display = nullptr;
};
