#pragma once
#include <QVector>
#include <QWidget>

class Studio;
class QFrame;
class QGridLayout;
class QScreen;

// Every shot at once, with the program (red) and the preview (green) large on
// top. Click a shot to put it in preview, double-click to cut to it. Used on a
// second screen, or as the whole régie for events.
class MultiviewWindow : public QWidget {
	Q_OBJECT
public:
	explicit MultiviewWindow(Studio *studio, QWidget *parent = nullptr);
	void placeOn(QScreen *screen, bool fullScreen);

protected:
	void keyPressEvent(class QKeyEvent *e) override;
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void rebuild();
	void refreshStates();

	Studio *m_studio;
	QGridLayout *m_tiles = nullptr;
	QVector<QFrame *> m_frames;
};
