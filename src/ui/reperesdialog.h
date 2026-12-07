#pragma once
#include <QDialog>
#include <functional>

class Studio;
class QVBoxLayout;
class QLabel;

// "Repères": every ★ moment, ✂ passage and chapter set during the live, with
// its time. Name the chapters, remove a mistake, copy the YouTube chapters,
// open the recording in the editing studio with all of them.
class ReperesDialog : public QDialog {
	Q_OBJECT
public:
	// offsetMs: session time when the recording started (times are shown from
	// there); openMontage: opens the last recording, empty when there is none.
	ReperesDialog(Studio *studio, qint64 offsetMs, std::function<void()> openMontage, QWidget *parent = nullptr);

private:
	void rebuild();
	QString chapters() const;
	Studio *m_studio;
	qint64 m_offset;
	QVBoxLayout *m_list = nullptr;
	QLabel *m_info = nullptr;
};
