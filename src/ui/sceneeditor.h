#pragma once
#include <obs.h>
#include <QDialog>
#include <QVector>

class Studio;

// What a source is ("Caméra", "Photo", "Lien vidéo"…) and its one-letter icon.
QString sourceKind(obs_source_t *src, QString *glyph = nullptr);
class SceneCanvas;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QCheckBox;
class QFrame;
class QSpinBox;

// "Composer la scène": one scene, as many elements as wanted, worked with the
// mouse on the picture (see SceneCanvas).
//  - left: add a source of the library (drag it onto the picture, or double
//    click), a photo, a video, a link, a text, a colour, or a new source;
//  - middle: the picture with its handles;
//  - right: the layers (top first: drag to reorder, eye, lock), the exact
//    numbers of the selected element, its frame and mask;
//  - bottom: the transition that brings this scene on air.
// Not modal: the régie keeps running behind it. Changes on the scene on air
// show live.
class SceneEditor : public QDialog {
	Q_OBJECT
public:
	SceneEditor(Studio *studio, int shot, QWidget *parent = nullptr);
	void setShot(int shot);
	int shot() const { return m_shot; }
	// Images of the editor in a few states, for the previews sent to the team.
	bool captureTour(const QString &folder);
	// A text element: drawn by the app in Sora Bold into a picture, so it
	// looks the same on every computer (no font to install). The words stay
	// in the source's settings, so "Modifier le texte" redraws it.
	static obs_source_t *createText(const QString &name, const QString &text, int size = 110);
	static bool isText(obs_source_t *src);
	static void setText(obs_source_t *src, const QString &text);
	static QString textOf(obs_source_t *src);
	// Ask the user and make a new source (one reference each, nullptr / empty
	// when cancelled): photos or videos, a link, a text, a plain colour.
	static QVector<obs_source_t *> askPhotosOrVideos(QWidget *parent);
	static obs_source_t *askLink(QWidget *parent);
	static obs_source_t *askText(QWidget *parent);
	static obs_source_t *askColor(QWidget *parent);

signals:
	void transitionsWanted(int shot); // open the Transitions panel for this scene

private:
	void refreshScenes();
	void refreshSources();
	void refreshLayers();
	void refreshProps();
	void refreshState();
	void addSource(obs_source_t *src, const QPointF *at = nullptr);
	void addPhotoOrVideo();
	void addLink();
	void addText();
	void addColor();
	void addNewSource();
	void addScene();
	void addElement(const QString &kind);
	void elementMenu();
	void setFrameValue(const char *key, double v);
	void setFrameSettings(obs_data_t *changes);
	void applyFit(const QString &how);
	void order(int how);
	void removeSelected();
	void duplicateSelected();
	void itemMenu(obs_sceneitem_t *item, const QPoint &global);
	void editText(obs_sceneitem_t *item);

	Studio *m_studio;
	int m_shot = -1;
	bool m_sync = false;
	SceneCanvas *m_canvas;
	QComboBox *m_scenes;
	QLabel *m_onAir;
	QLineEdit *m_sourceFilter;
	QListWidget *m_sources;
	QListWidget *m_layers;
	QFrame *m_props;
	QLabel *m_propTitle;
	QDoubleSpinBox *m_x, *m_y, *m_w, *m_h, *m_rot;
	QComboBox *m_shape;
	QSlider *m_radius, *m_border, *m_opacity;
	QPushButton *m_borderColor, *m_mask, *m_maskClear;
	QCheckBox *m_maskInvert;
	QComboBox *m_transition;
	QSpinBox *m_transMs;
};
