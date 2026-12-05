#pragma once
#include <QMainWindow>
#include <QVector>

class Engine;
class Studio;
class AudioMixer;
class Broadcaster;
class Habillage;
class VuMeter;
class SourceDisplay;
class QLabel;
class QSlider;
class QPushButton;

// Main screen of the software ("la régie"), following interface v5:
// program large on the left, preview + controls on the right, shots below.
class RegieWindow : public QMainWindow {
	Q_OBJECT
public:
	RegieWindow(Engine *engine, Studio *studio, AudioMixer *mixer, Broadcaster *broadcaster,
		    Habillage *habillage, QWidget *parent = nullptr);

protected:
	void keyPressEvent(class QKeyEvent *e) override;
	void paintEvent(class QPaintEvent *e) override;

private:
	QWidget *buildTopBar();
	QWidget *buildProgram();
	QWidget *buildPreview();
	QWidget *buildDirectorPanel();
	QWidget *buildTransitionPanel();
	QWidget *buildAudioPanel();
	void refreshTitles();
	void rebuildAudio();
	void openAddSource();
	void openAudioConsole();
	void openCompose();
	void openDiffusion();
	void toggleRecording();
	void openViewEditor(int shot);
	void refreshStatus();
	void openHabillage();
	void rebuildGraphics();

	Engine *m_engine;
	Studio *m_studio;
	AudioMixer *m_mixer;
	Broadcaster *m_broadcaster;
	Habillage *m_habillage;
	class QGridLayout *m_gfxGrid = nullptr;
	QPushButton *m_recChip = nullptr, *m_liveChip = nullptr;
	VuMeter *m_masterMeter = nullptr;
	SourceDisplay *m_previewDisplay = nullptr;
	QLabel *m_programName = nullptr, *m_programSub = nullptr;
	QLabel *m_previewName = nullptr, *m_previewSub = nullptr;
	QLabel *m_engineChip = nullptr, *m_diskChip = nullptr, *m_clockChip = nullptr;
	QLabel *m_markerInfo = nullptr;
	QSlider *m_tbar = nullptr;
	QVector<QPushButton *> m_transitionButtons;
	QPixmap m_ribbon;
	class QHBoxLayout *m_meters = nullptr;
};
