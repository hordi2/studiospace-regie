#pragma once
#include <QFrame>

class Vertical;
class Broadcaster;
class SourceDisplay;
class QLabel;
class QPushButton;
class QSlider;

// The 9:16 picture right on the régie's screen, in a phone-shaped frame, so
// the team sees what TikTok, Reels and Shorts really get: the programme cut to
// 9:16 with the habillage laid out again. Cadrage slider (which part of the
// 16:9 picture), on / off of the vertical output, ⚙ for all the settings.
class PhoneMonitor : public QFrame {
	Q_OBJECT
public:
	PhoneMonitor(Vertical *vertical, Broadcaster *broadcaster, QWidget *parent = nullptr);
	QSize sizeHint() const override;

signals:
	void settingsWanted();
	void hideWanted();

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void refresh();
	void placePhone();

	Vertical *m_vertical;
	Broadcaster *m_broadcaster;
	QWidget *m_stage;
	QFrame *m_phone;
	SourceDisplay *m_display;
	QPushButton *m_onOff;
	QSlider *m_framing;
	QLabel *m_info;
};
