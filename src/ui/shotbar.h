#pragma once
#include <QFrame>
#include <QVector>

class Studio;
class SourceDisplay;
class QLabel;
class QHBoxLayout;
class QButtonGroup;

// One shot in the bottom bar: live image, name, number, program/preview border.
class ShotTile : public QFrame {
	Q_OBJECT
public:
	ShotTile(Studio *studio, int index, QWidget *parent = nullptr);
	void setState(const QString &state); // "program", "preview" or ""
	int index() const { return m_index; }
signals:
	void clicked(int index);
	void doubleClicked(int index);
	void renameRequested(int index);
	void removeRequested(int index);
	void frameRequested(int index);
	void viewRequested(int index);
	void tuneRequested(int index);
protected:
	void contextMenuEvent(class QContextMenuEvent *e) override;
	void mousePressEvent(class QMouseEvent *e) override;
	void mouseDoubleClickEvent(class QMouseEvent *e) override;
private:
	int m_index;
	bool m_single;
	SourceDisplay *m_display;
};

// Bottom of the régie: group tabs + every shot as a tile.
// Click = preview, double click = straight to program.
class ShotBar : public QFrame {
	Q_OBJECT
public:
	explicit ShotBar(Studio *studio, QWidget *parent = nullptr);
signals:
	void addRequested();
	void composeRequested();
	void frameRequested(int index);
private:
	void rebuild();
	void refreshStates();
	void filter(const QString &group);
	void resizeEvent(QResizeEvent *e) override;
	int perPage() const;
	Studio *m_studio;
	int m_page = 0;
	class QPushButton *m_prev = nullptr, *m_next = nullptr;
	class QLabel *m_pageLabel = nullptr;
	QHBoxLayout *m_tabs;
	QHBoxLayout *m_tiles;
	QButtonGroup *m_tabGroup;
	QVector<ShotTile *> m_tileWidgets;
	QString m_group;
};
