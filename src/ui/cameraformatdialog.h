#pragma once
#include "core/camformat.h"
#include <obs.h>
#include <QDialog>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QTimer;

// "Qualité de l'image" of one camera: resolution and frames per second, among
// the modes the device announces. Applied at once, saved with the source.
class CameraFormatDialog : public QDialog {
	Q_OBJECT
public:
	explicit CameraFormatDialog(obs_source_t *source, QWidget *parent = nullptr);
	~CameraFormatDialog() override;
	// Menu entry for this source, or false when it is not a camera.
	static bool offers(obs_source_t *source);

private:
	void load();
	void fillRates();
	void choose(int mode, double fps);
	void showReceived();

	obs_source_t *m_source;
	QVector<camformat::Mode> m_modes;
	int m_mode = -1;
	QHBoxLayout *m_sizes = nullptr, *m_rates = nullptr;
	QButtonGroup *m_sizeGroup = nullptr, *m_rateGroup = nullptr;
	QLabel *m_note = nullptr, *m_received = nullptr, *m_state = nullptr;
	QTimer *m_timer = nullptr;
};
