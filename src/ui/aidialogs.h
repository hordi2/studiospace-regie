#pragma once
#include <QDialog>

class Transcriber;
class AutoDirector;
class AudioMixer;
class Studio;
class QLabel;
class QPushButton;
class QProgressBar;
class QComboBox;
class QCheckBox;

// "Sous-titres en direct": language, model download, start/stop, what is
// being heard, on air or not.
class SubtitlesDialog : public QDialog {
	Q_OBJECT
public:
	SubtitlesDialog(Transcriber *t, bool *onAir, QWidget *parent = nullptr);

private:
	void refresh();
	Transcriber *m_t;
	QComboBox *m_model = nullptr, *m_lang = nullptr;
	QCheckBox *m_translate = nullptr;
	class QLineEdit *m_vocab = nullptr;
	QPushButton *m_download = nullptr, *m_start = nullptr;
	QProgressBar *m_progress = nullptr;
	QLabel *m_state = nullptr, *m_now = nullptr, *m_last = nullptr;
};

// "Règles du réalisateur auto": which microphone calls which shot, and timings.
class DirectorRulesDialog : public QDialog {
	Q_OBJECT
public:
	DirectorRulesDialog(AutoDirector *d, AudioMixer *mixer, Studio *studio, QWidget *parent = nullptr);
};
