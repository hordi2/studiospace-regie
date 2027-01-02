#pragma once
#include <memory>
#include <QFrame>
#include <QVector>

class Studio;
class SourceDisplay;
class QLabel;
class QHBoxLayout;
class QGridLayout;
class QButtonGroup;

// One shot in the bottom bar: live image, name, number, program/preview border.
class ShotTile : public QFrame {
	Q_OBJECT
public:
	ShotTile(Studio *studio, int index, QWidget *parent = nullptr);
	void setState(const QString &state); // "program", "preview" or ""
	// Narrow tiles (beside the programme): no badge, the outline tells the state.
	void setCompact(bool on);
	int index() const { return m_index; }
signals:
	void clicked(int index);
	void doubleClicked(int index);
	void renameRequested(int index);
	void removeRequested(int index);
	void frameRequested(int index);
	void viewRequested(int index);
	void tuneRequested(int index);
	void formatRequested(int index);
	void filtersRequested(int index, bool scene);
	void sceneEditRequested(int index);
	void sceneDuplicateRequested(int index);
	void sceneTransitionRequested(int index);
protected:
	void contextMenuEvent(class QContextMenuEvent *e) override;
	void mousePressEvent(class QMouseEvent *e) override;
	void mouseDoubleClickEvent(class QMouseEvent *e) override;
private:
	int m_index;
	bool m_compact = false;
	bool m_single;
	bool m_camera = false; // its source is a camera: "Qualité de l'image"
	SourceDisplay *m_display;
	QLabel *m_badge = nullptr;
	QLabel *m_camBadge = nullptr;
	std::shared_ptr<struct obs_weak_source> m_weak; // its single input
	void refreshCamera(struct obs_source *src);
};

// Bottom of the régie: group tabs + every shot as a tile.
// Click = preview, double click = straight to program.
class ShotBar : public QFrame {
	Q_OBJECT
public:
	explicit ShotBar(Studio *studio, QWidget *parent = nullptr);
	// Row: under the picture. Column: beside the programme (Réalisateur view).
	// Grid: every shot the same size (Grille view).
	enum Layout { Row, Column, Grid };
	void setLayoutMode(Layout l);
	Layout layoutMode() const { return m_layout; }
	// Grid arrangement: 0 all the same size, 1 rows of 3, 2 one big then the others below.
	void setGridStyle(int style);
	int gridStyle() const { return m_gridStyle; }
signals:
	void addRequested();
	void composeRequested();
	void frameRequested(int index);
	void sceneEditRequested(int index);
	void sceneTransitionRequested(int index);
private:
	void rebuild();
	void refreshStates();
	void filter(const QString &group);
	void resizeEvent(QResizeEvent *e) override;
	int perPage() const;
	void layGrid(const QVector<QWidget *> &page);
	class QPushButton *m_addPill = nullptr;
	Studio *m_studio;
	int m_page = 0;
	class QPushButton *m_prev = nullptr, *m_next = nullptr;
	class QLabel *m_pageLabel = nullptr;
	QHBoxLayout *m_tabs;
	QGridLayout *m_tiles;
	Layout m_layout = Row;
	int m_gridStyle = 0;
	int m_bigShot = -1;
	QWidget *m_compose = nullptr, *m_hint = nullptr, *m_add = nullptr;
	QButtonGroup *m_tabGroup;
	QVector<ShotTile *> m_tileWidgets;
	QString m_group;
};
