#pragma once
#include "core/sourcecatalog.h"
#include <QDialog>
#include <obs.h>

class Studio;
class SourceDisplay;
class QListWidget;
class QLabel;
class QLineEdit;
class QComboBox;
class QPushButton;
class QStackedWidget;

// "Ajouter une source" (interface v5, screen 8): choose a kind on the left,
// a device in the middle, check the live preview on the right, add it.
class AddSourceDialog : public QDialog {
	Q_OBJECT
public:
	AddSourceDialog(Studio *studio, QWidget *parent = nullptr);
	~AddSourceDialog() override;
	// The source added last (still alive in the library), or nullptr.
	obs_source_t *added() const { return m_added; }

private:
	void selectCategory(int row);
	void selectDevice(const QString &value, const QString &label);
	void refreshDevices();
	void showCameraReport();
	void addToRegie();
	void clearCandidate();

	Studio *m_studio;
	QVector<SourceCategory> m_categories;
	int m_category = -1;
	QListWidget *m_kinds;
	QStackedWidget *m_middle;
	QListWidget *m_devices;
	QLabel *m_devicesTitle, *m_info, *m_phoneUrl, *m_netHelp, *m_netKey, *m_fileHelp, *m_linkHelp, *m_guestLink, *m_guestQr, *m_guestHelp, *m_guestVoice;
	QLineEdit *m_name, *m_link;
	QPushButton *m_findCams = nullptr;
	// "Caméra par câble": help under the list (permission, plugged devices
	// without picture), the button to the system's camera privacy page, and
	// the timer that refreshes the list when something is plugged or unplugged.
	QLabel *m_devHelp = nullptr;
	QPushButton *m_camSettings = nullptr, *m_camDiag = nullptr;
	class QTimer *m_devTimer = nullptr;
	QString m_devSignature;
	bool m_askedCamera = false;
	QPushButton *m_pick;
	QComboBox *m_group;
	class QCheckBox *m_makeScene;
	class QCheckBox *m_camSound = nullptr;
	obs_source_t *m_added = nullptr;
	SourceDisplay *m_preview;
	QPushButton *m_add;
	obs_source_t *m_candidate = nullptr; // input being previewed, not yet in the régie
	QString m_candidateValue;
	// OBS / vMix page.
	QWidget *m_obsBox = nullptr;
	class QButtonGroup *m_obsProto = nullptr, *m_obsApp = nullptr;
	QLabel *m_obsSteps = nullptr, *m_obsSignal = nullptr;
	QString m_obsAddress, m_obsKey;
	void refreshObs();
};
