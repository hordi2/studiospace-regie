#pragma once
#include <obs.h>
#include <QImage>
#include <QJsonArray>
#include <QLineF>
#include <QMetaType>
#include <QMutex>
#include <QTimer>
#include <QVector>
#include <QWidget>
#include <atomic>

class Studio;

Q_DECLARE_OPAQUE_POINTER(obs_sceneitem_t *)
Q_DECLARE_METATYPE(obs_sceneitem_t *)

// The picture of one scene, worked with the mouse like in a design tool:
//  - click an element to select it (the top one under the cursor);
//  - drag it to move it (it snaps to the edges and the middle of the picture
//    and of the other elements; hold Ctrl / Cmd to move freely);
//  - drag a corner to make it bigger or smaller (Shift = free shape), a side
//    to make it wider or taller, Alt + a side to crop it;
//  - drag the round handle above it to turn it (Shift = steps of 15°);
//  - wheel = size, Shift + wheel = turn; arrows = nudge (Shift = 10 px);
//  - drop a source from the list onto the picture to add it there.
// The picture comes from libobs (rendered in the render thread, read back a
// little smaller than the screen), handles and guides are drawn by Qt.
class SceneCanvas : public QWidget {
	Q_OBJECT
public:
	SceneCanvas(Studio *studio, QWidget *parent = nullptr);
	~SceneCanvas() override;

	void setShot(int shot);
	int shot() const { return m_shot; }
	obs_sceneitem_t *selected() const { return m_selected; }
	void select(obs_sceneitem_t *item); // nullptr = nothing
	// Canvas position (pixels of the programme) under a widget point.
	QPointF toCanvas(const QPointF &p) const;

	// Edits that are not mouse drags (layer order, frame, delete) call these
	// around the change so it can be undone.
	void beginEdit();
	void endEdit();
	void undo();
	void redo();

	// Wait until a picture of the scene has arrived (captures, tests).
	bool waitFrame(int ms);

signals:
	void selectionChanged(obs_sceneitem_t *item);
	void edited();                              // an element moved / changed
	void dropped(const QString &sourceName, QPointF canvasPos);
	void contextMenuWanted(obs_sceneitem_t *item, QPoint globalPos);
	void deleteWanted();
	void duplicateWanted();

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dropEvent(QDropEvent *e) override;
	void leaveEvent(QEvent *) override;

private:
	static QString sourceName(obs_sceneitem_t *item);
	void reselect(const QString &name, int index);
	struct Box {
		QPointF p0, ux, uy; // corner (u=0, v=0) and the two sides, canvas pixels
		QPointF at(double u, double v) const { return p0 + ux * u + uy * v; }
		QPointF center() const { return at(0.5, 0.5); }
	};
	static Box boxOf(obs_sceneitem_t *item);
	QVector<obs_sceneitem_t *> items() const; // bottom to top
	obs_sceneitem_t *itemAt(const QPointF &canvasPos) const;
	QRectF pictureRect() const;
	QPointF toWidget(const QPointF &c) const;
	// Handle under the cursor: -1 none, 0..7 sides and corners, 8 = turn.
	int handleAt(const QPointF &widgetPos) const;
	QPointF handleUV(int h) const;
	void updateCursor(const QPointF &widgetPos, Qt::KeyboardModifiers mods);
	void setShape(Qt::CursorShape s);
	void applyResize(const QPointF &canvasPos, Qt::KeyboardModifiers mods);
	void applyMove(const QPointF &canvasPos, Qt::KeyboardModifiers mods);
	void applyRotate(const QPointF &canvasPos, Qt::KeyboardModifiers mods);
	void applyCrop(const QPointF &canvasPos);
	void nudge(double dx, double dy);

	static void renderCallback(void *param, uint32_t cx, uint32_t cy);
	void pickScene(); // UI thread: the scene the graphics thread draws
	void grab(); // render thread
	void grabScene(obs_source_t *scene);

	Studio *m_studio;
	int m_shot = -1;
	obs_sceneitem_t *m_selected = nullptr; // one reference
	uint32_t m_W, m_H;

	// Scene drawn by the graphics thread, a weak reference taken in the UI
	// thread (the list of scenes itself is never read from the graphics thread).
	QMutex m_sceneLock;
	obs_weak_source_t *m_scene = nullptr;

	// Picture read back from libobs.
	QMutex m_imgLock;
	QImage m_image;
	bool m_fresh = false;
	gs_texrender_t *m_texrender = nullptr;
	gs_stagesurf_t *m_stage = nullptr;
	uint32_t m_stageW = 0, m_stageH = 0;
	bool m_staged = false;
	std::atomic<uint32_t> m_grabW{960}, m_grabH{540};
	QTimer m_repaint;

	// Current drag.
	enum Drag { None, Move, Resize, Rotate, Crop } m_drag = None;
	int m_handle = -1;
	QPointF m_pressCanvas;
	QPointF m_startPos;         // element centre at press
	double m_startRot = 0;
	QSizeF m_startSize;         // box at press
	QPointF m_anchor;           // fixed point while resizing / cropping
	obs_sceneitem_crop m_startCrop = {};
	QVector<QLineF> m_guides;   // snapping lines shown while dragging (canvas pixels)
	int m_hover = -1;

	// Undo inside the editor: states of the scene before each edit.
	QJsonArray m_before;
	bool m_editing = false;
	QVector<QJsonArray> m_undo, m_redo;
};
