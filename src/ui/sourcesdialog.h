#pragma once
#include <obs.h>
#include <QDialog>

class Studio;
class QListWidget;
class QLineEdit;

// "Sources": the library of everything plugged into the régie (cameras,
// phones, guests, screens, videos, photos, links, sounds…), apart from the
// scenes. A source here shows nowhere until a scene uses it.
class SourcesDialog : public QDialog {
	Q_OBJECT
public:
	SourcesDialog(Studio *studio, QWidget *parent = nullptr);
signals:
	void editScene(int shot); // open the scene editor on this scene
private:
	void refresh();
	obs_source_t *current() const;
	Studio *m_studio;
	QListWidget *m_list;
	QLineEdit *m_filter;
};
