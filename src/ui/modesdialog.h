#pragma once
#include <QDialog>

class Modes;
class QListWidget;
class QWidget;

// "Modes": the five preset modes and the team's own, each editable.
class ModesDialog : public QDialog {
	Q_OBJECT
public:
	explicit ModesDialog(Modes *modes, QWidget *parent = nullptr);

private:
	void rebuildList();
	void buildEditor(int i);

	Modes *m_modes;
	QListWidget *m_list = nullptr;
	QWidget *m_editor = nullptr;
	int m_selected = 0;
};
