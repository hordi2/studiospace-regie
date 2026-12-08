#pragma once
#include <QPushButton>

// A button of the left rail: a line icon over a small caption, drawn by hand
// so that it looks the same on Mac and Windows. Its text is "glyph\nCAPTION":
// the glyph names the icon (▢ ▦ ◧ ✦ ◈ ＋ ⧉ ▯ ◎ ◉ ✂ ▣ ⇥ ▤ ⌘ ❝ ◐ ⚙).
class RailButton : public QPushButton {
	Q_OBJECT
public:
	explicit RailButton(const QString &text, QWidget *parent = nullptr);
	QSize sizeHint() const override { return {56, 52}; }
	QSize minimumSizeHint() const override { return sizeHint(); }

protected:
	void paintEvent(QPaintEvent *) override;
	void enterEvent(QEnterEvent *) override;
	void leaveEvent(QEvent *) override;

private:
	bool m_hover = false;
};
