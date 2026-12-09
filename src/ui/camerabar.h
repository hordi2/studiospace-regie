#pragma once
#include <QFrame>
#include <QPointer>

class Studio;
class CameraLink;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QStackedWidget;

// "Réglages caméra": the bar of the camera in preview (or chosen by hand),
// as on the camera's own screen: ISO, shutter, iris, white balance, tint, ND,
// focus, LUT, recording on its card, card time left and battery.
class CameraBar : public QFrame {
	Q_OBJECT
public:
	explicit CameraBar(Studio *studio, QWidget *parent = nullptr);
	// For tests and captures: drive this shot's camera.
	void follow(int shot);
	void configure(int shot); // the "Relier une caméra" dialog
	void lutMenu();           // the look of this camera

private:
	void bindToShot(int shot);
	void refresh();
	void copyToAll();
	void presetsMenu();
	struct obs_source *shotSource() const;
	QList<CameraLink *> allCameras() const;
	QPushButton *valueButton();
	Studio *m_studio;
	int m_shot = -1;
	bool m_pinned = false; // chosen by hand: does not follow the preview
	QPointer<CameraLink> m_link;
	QStackedWidget *m_stack = nullptr;
	QPushButton *m_cam = nullptr, *m_iso = nullptr, *m_shutter = nullptr, *m_irisVal = nullptr, *m_wb = nullptr,
		    *m_tint = nullptr, *m_nd = nullptr, *m_af = nullptr, *m_lut = nullptr, *m_rec = nullptr, *m_copy = nullptr,
		    *m_presets = nullptr;
	QPushButton *m_irisMinus = nullptr, *m_irisPlus = nullptr;
	QLabel *m_isoLabel = nullptr, *m_card = nullptr, *m_battery = nullptr, *m_info = nullptr, *m_emptyName = nullptr;
};
