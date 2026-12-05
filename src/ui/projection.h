#pragma once
#include <QWidget>

class Habillage;
class Broadcaster;
class QLabel;
class QScreen;

// Screens for the room, opened on another monitor or projector:
//  - the program as it goes out (with its habillage),
//  - the verses alone, big, for the congregation,
//  - the speaker's return screen: program, clock, live time, régie note.
enum class ProjectionMode { RoomProgram, RoomVerses, SpeakerReturn };

class ProjectionWindow : public QWidget {
	Q_OBJECT
public:
	ProjectionWindow(ProjectionMode mode, Habillage *habillage, Broadcaster *broadcaster, QScreen *screen,
			 bool fullScreen, QWidget *parent = nullptr);
	static QString modeLabel(ProjectionMode m);
	ProjectionMode mode() const { return m_mode; }

protected:
	void keyPressEvent(class QKeyEvent *e) override;
	void mouseDoubleClickEvent(class QMouseEvent *e) override;

private:
	void refreshSpeaker();

	ProjectionMode m_mode;
	Habillage *m_h;
	Broadcaster *m_b;
	QLabel *m_clock = nullptr, *m_live = nullptr, *m_note = nullptr, *m_verse = nullptr;
};
