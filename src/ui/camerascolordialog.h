#pragma once
#include <obs.h>
#include <QDialog>
#include <QVector>

class Engine;
class QComboBox;
class QLabel;
class QCheckBox;
class QSlider;

// Colour of all the cameras at once, during the live: one common ambiance
// over every camera, each camera matched to the main one, a correction
// copied from one camera to others, ambiances saved and recalled.
class CamerasColorDialog : public QDialog {
	Q_OBJECT
public:
	CamerasColorDialog(Engine *engine, const QVector<obs_source_t *> &cameras, QWidget *parent = nullptr);
	~CamerasColorDialog() override;

	// Used by tests and captures.
	void chooseAmbiance(const QString &key);
	void matchAll();
	QString matchReport() const;
	// Captures: still pictures instead of the live displays (which a screen
	// grab cannot read).
	void usePictures();

private:
	QVector<obs_source_t *> checkedCameras() const;
	void pushAmbiance();
	void refreshSliders();
	void refreshAmbianceList(const QString &select = QString());

	Engine *m_engine;
	QVector<obs_source_t *> m_cams;
	QVector<QCheckBox *> m_use;
	QVector<QWidget *> m_displays;
	QVector<QLabel *> m_stills;
	obs_data_t *m_amb = nullptr;
	struct Bind {
		QSlider *s;
		const char *key;
		double scale;
	};
	QVector<Bind> m_binds;
	QComboBox *m_ambList = nullptr, *m_main = nullptr, *m_copyFrom = nullptr;
	QLabel *m_report = nullptr;
	bool m_sync = false;
};
