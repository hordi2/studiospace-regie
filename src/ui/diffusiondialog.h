#pragma once
#include <QDialog>

class Broadcaster;
class QVBoxLayout;
class QPushButton;
class QLabel;
class QComboBox;

// "Diffusion" (interface v5, screen 18): every destination with its key and
// live status, the quality, recording, and the big "Passer en direct" button.
class DiffusionDialog : public QDialog {
	Q_OBJECT
public:
	DiffusionDialog(Broadcaster *b, QWidget *parent = nullptr);

private:
	void rebuild();
	void refreshLive();
	QWidget *makeRow(int i);

	Broadcaster *m_b;
	QVBoxLayout *m_rows = nullptr;
	QPushButton *m_go = nullptr, *m_rec = nullptr;
	QLabel *m_summary = nullptr, *m_error = nullptr, *m_recInfo = nullptr;
	QVector<QLabel *> m_statusLabels;
	bool m_editing = false;
};
