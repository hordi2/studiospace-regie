#pragma once
#include <QDialog>
#include <obs.h>

class AudioMixer;
class QHBoxLayout;
class VuMeter;
class QLabel;

// "Console audio" (interface v5, screen 4): one strip per microphone and per
// shot with sound, a master strip, and "+ Micro" to plug a new voice in.
class AudioConsole : public QDialog {
	Q_OBJECT
public:
	AudioConsole(AudioMixer *mixer, QWidget *parent = nullptr);
	// Refreshes the strips (after the clap sync changed the delays).
	void refresh() { rebuild(); }

signals:
	void clapWanted();

private:
	void rebuild();
	void addMicMenu();
	void addDesk(const QString &device, int channels);
	QWidget *makeStrip(obs_source_t *src, const QString &name, const QString &kind, int micIndex);

	AudioMixer *m_mixer;
	QHBoxLayout *m_strips = nullptr;
	VuMeter *m_master = nullptr;
	QLabel *m_masterDb = nullptr;
};
