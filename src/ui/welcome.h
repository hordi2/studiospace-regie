#pragma once
#include <QDialog>
#include <functional>

class Modes;
class Vertical;
class Broadcaster;
class QStackedWidget;
class QPushButton;
class QLabel;

// First launch: four short steps (language, kind of show, formats and
// folder, first camera), then the régie opens ready to use.
class WelcomeWizard : public QDialog {
	Q_OBJECT
public:
	WelcomeWizard(Modes *modes, Vertical *vertical, Broadcaster *broadcaster, QWidget *parent = nullptr);
	bool addCameraNow() const { return m_addCamera; }
	static bool needed(); // never finished on this computer
	// Tests: a picture of each step.
	int captureSteps(const QString &dir);

private:
	void go(int step);
	void finish(bool addCamera);
	Modes *m_modes;
	Vertical *m_vertical;
	Broadcaster *m_broadcaster;
	QStackedWidget *m_pages = nullptr;
	QPushButton *m_back = nullptr, *m_next = nullptr;
	QLabel *m_dots = nullptr;
	bool m_addCamera = false;
	int m_mode = 0;
};
