#pragma once
#include <QDialog>

class ScriptHost;
class QListWidget;
class QPlainTextEdit;

// Turn scripts on and off, open their folder, read what they say.
class ScriptsDialog : public QDialog {
	Q_OBJECT
public:
	ScriptsDialog(ScriptHost *host, QWidget *parent = nullptr);

private:
	void refresh();
	ScriptHost *m_host;
	QListWidget *m_list;
	QPlainTextEdit *m_log;
};
