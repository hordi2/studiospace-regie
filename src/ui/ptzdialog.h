#pragma once
#include <QDialog>
#include <QVector>
#include <obs.h>

class Studio;
class Ptz;
class SourceDisplay;
class QComboBox;
class QLineEdit;
class QSpinBox;
class QSlider;
class QPushButton;
class QLabel;

// "Caméras PTZ": choose a camera, move it with the pad, zoom, and call back
// its memorised positions (presets) during the live.
class PtzDialog : public QDialog {
	Q_OBJECT
public:
	PtzDialog(Studio *studio, QWidget *parent = nullptr);

private:
	void selectCamera(int i);
	void saveSettings();
	float speed() const;

	Studio *m_studio;
	Ptz *m_ptz;
	QVector<obs_source_t *> m_cameras; // inputs, not owned
	QComboBox *m_camera = nullptr;
	SourceDisplay *m_view = nullptr;
	QComboBox *m_protocol = nullptr;
	QLineEdit *m_host = nullptr;
	QSpinBox *m_port = nullptr;
	QSlider *m_speed = nullptr;
	QPushButton *m_store = nullptr;
	QLabel *m_state = nullptr;
	class CamFinder *m_finder = nullptr;
	QPushButton *m_search = nullptr;
	QVector<QComboBox *> m_shotPresets; // one per shot of the selected camera
	class QVBoxLayout *m_shotBox = nullptr;
	void rebuildShotPresets();
};
