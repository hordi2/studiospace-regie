#pragma once
#include <obs.h>
#include <QFrame>

class Studio;
class QLabel;
class QListWidget;
class QPushButton;

// « Sources de la scène », always on the régie's main screen, like the
// Sources dock of OBS: click a scene (it goes to the preview) and its
// elements are listed here, the one in front first.
//  - eye: show / hide, padlock: no more moving it by mistake;
//  - ▲ ▼ (or drag in the list): one in front of the other;
//  - ＋: a new source of any kind (camera, screen, window, sound, web page,
//    photo, video, link, text, colour, element, another scene…) or a source
//    already made, reused from another scene;
//  - －: out of this scene (the source stays in the library);
//  - ✥: place the elements with the mouse right on the preview picture.
// The scene on air can be changed too: it shows live.
class SourcesPanel : public QFrame {
	Q_OBJECT
public:
	explicit SourcesPanel(Studio *studio, QWidget *parent = nullptr);
	int shot() const { return m_shot; }
	obs_sceneitem_t *current() const;
	// The ✥ button pressed or not (the preview picture is worked with the mouse).
	void setPlacing(bool on);
	// Selection made elsewhere (on the preview picture): shown in the list.
	void selectItem(obs_sceneitem_t *item);
	// Tests: elements of the scene, in front first, as "name[ caché][ verrouillé]".
	QStringList rows() const;
	// Tests: same actions as the buttons.
	void moveCurrent(int how); // 0 front, 1 up, 2 down, 3 back
	void toggleVisible(obs_sceneitem_t *item);
	void toggleLocked(obs_sceneitem_t *item);
	// The camera's sound, on or off (cameras only).
	void toggleSound(obs_source_t *camera);
	void addExisting(obs_source_t *src);

signals:
	void itemSelected(obs_sceneitem_t *item);
	void placingWanted(bool on);
	void composeWanted(int shot);   // open « Composer la scène » on this scene
	void newSourceWanted(int shot); // open « Ajouter une source », then add it here

public slots:
	void refresh();
	void refreshSoon(); // once, at the next turn of the event loop
	void addSource(obs_source_t *src); // to the scene shown (new or already made)

private:
	void setShot(int shot);
	void addMenu();
	void itemMenu(obs_sceneitem_t *item, const QPoint &global);
	void removeCurrent();
	void edited();
	void applyListOrder();
	QVector<obs_sceneitem_t *> items() const; // bottom to top

	Studio *m_studio;
	int m_shot = -1;
	bool m_sync = false;
	bool m_refreshPending = false;
	QLabel *m_title, *m_state, *m_empty;
	QListWidget *m_list;
	QPushButton *m_add, *m_remove, *m_up, *m_down, *m_place, *m_more;
};
