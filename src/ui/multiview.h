#pragma once
#include <QVector>
#include <QWidget>

class Studio;
class MultiviewCanvas;
class QScreen;

// Every shot at once, with the program (red) and the preview (green) large on
// top. Click a shot to put it in preview, double-click to cut to it. Used on a
// second screen, or as the whole régie for events.
//
// The whole window is ONE native surface: libobs draws the programme, the
// preview and every shot into it, then the frames and names painted by Qt on
// top. One surface per shot made the engine switch surfaces 20 times a frame
// and the pictures stuttered as soon as many shots were shown.
class MultiviewWindow : public QWidget {
	Q_OBJECT
public:
	explicit MultiviewWindow(Studio *studio, QWidget *parent = nullptr);
	void placeOn(QScreen *screen, bool fullScreen);

protected:
	void keyPressEvent(class QKeyEvent *e) override;

private:
	Studio *m_studio;
	MultiviewCanvas *m_canvas;
};
