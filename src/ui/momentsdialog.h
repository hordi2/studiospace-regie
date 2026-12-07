#pragma once
#include <QDialog>

class Moments;
class Broadcaster;
class QGridLayout;

// "Moments forts": every ★ of the live becomes a clip ready to post. Watch,
// rename, open the folder.
class MomentsDialog : public QDialog {
	Q_OBJECT
public:
	MomentsDialog(Moments *m, Broadcaster *b, QWidget *parent = nullptr);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void rebuild();
	void openInEditor(int i);
	Moments *m_moments;
	Broadcaster *m_broadcaster;
	QGridLayout *m_grid = nullptr;
};
