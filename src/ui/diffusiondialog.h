#pragma once
#include <QDialog>
#include "core/broadcaster.h"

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
	class NetTest *m_test = nullptr;
	LivePlan m_plan; // last network test, shown on each row
	QLabel *m_testInfo = nullptr;
	QPushButton *m_testBtn = nullptr, *m_applyBtn = nullptr;
	bool m_editing = false;
};
