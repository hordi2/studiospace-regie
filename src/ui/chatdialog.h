#pragma once
#include <QDialog>

class LiveChat;
class Habillage;
class QListWidget;
class QLabel;
class QPushButton;

// The live comments next to the régie, and one click to show a comment on
// screen (a name bar: the viewer's name and the message).
class ChatDialog : public QDialog {
	Q_OBJECT
public:
	ChatDialog(LiveChat *chat, Habillage *habillage, QWidget *parent = nullptr);

private:
	void refresh();
	void showOnAir(int row);
	int chatGraphic() const;
	LiveChat *m_chat;
	Habillage *m_h;
	QListWidget *m_list;
	QLabel *m_status;
	QPushButton *m_go, *m_hide;
	int m_shown = 0;
};
