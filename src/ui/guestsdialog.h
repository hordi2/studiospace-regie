#pragma once
#include <QDialog>

class Studio;
class GuestHub;
class QVBoxLayout;
class QLineEdit;
class QComboBox;
class QLabel;

// "Invités à distance": one link per guest, live picture, state of the call,
// and where guests connect (Internet relay or this computer).
class GuestsDialog : public QDialog {
	Q_OBJECT
public:
	GuestsDialog(Studio *studio, GuestHub *hub, QWidget *parent = nullptr);

private:
	void rebuild();
	void invite();

	Studio *m_studio;
	GuestHub *m_hub;
	QVBoxLayout *m_list;
	QLineEdit *m_name;
	QComboBox *m_where;
	QLabel *m_whereInfo;
	QString m_signature;
};
