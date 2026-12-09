#pragma once
#include <QDialog>
#include <QVector>

class Studio;
class AudioMixer;
class Engine;
class ClapSync;
class QComboBox;
class QLabel;
class QPushButton;
class QCheckBox;
class QVBoxLayout;
struct obs_source;

// "Synchro au clap": choose the camera, tick the microphones, press Écouter,
// clap once in front of the camera; each microphone gets its delay.
class ClapSyncDialog : public QDialog {
	Q_OBJECT
public:
	ClapSyncDialog(Studio *studio, AudioMixer *mixer, Engine *engine, QWidget *parent = nullptr);
	// For tests: picks the camera by shot index and starts listening.
	void listen(int shot = -1, int ms = 5000);
	ClapSync *sync() const { return m_sync; }

private:
	void showResults(bool ok);
	Studio *m_studio;
	AudioMixer *m_mixer;
	ClapSync *m_sync;
	QComboBox *m_camera;
	QVector<QPair<QCheckBox *, obs_source *>> m_mics;
	QPushButton *m_listen, *m_apply;
	QLabel *m_state;
	QVBoxLayout *m_resultBox;
};
