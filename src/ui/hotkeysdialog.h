#pragma once
#include <QDialog>
#include <QKeySequence>
#include <QString>
#include <QVector>

class QCheckBox;
class QKeySequenceEdit;
class QLabel;

// "Raccourcis globaux": the régie answers these keys even when another
// window is in front. Off until the operator turns them on.
namespace hotkeys {
struct Action {
	int id;
	QString label;
	QKeySequence fallback;
};
const QVector<Action> &actions();
bool enabled();
void setEnabled(bool on);
QKeySequence sequence(int id);
void setSequence(int id, const QKeySequence &seq);
// Registers every combination (or none when off). Returns the ids the
// system refused (taken by another program).
QVector<int> apply();
} // namespace hotkeys

class HotkeysDialog : public QDialog {
	Q_OBJECT
public:
	explicit HotkeysDialog(QWidget *parent = nullptr);

private:
	void refresh();
	QCheckBox *m_on;
	QVector<QKeySequenceEdit *> m_edits;
	QVector<QLabel *> m_states;
};
