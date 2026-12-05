#pragma once
#include <QDialog>
#include <QVector>
#include <obs.h>

class Studio;
class SourceDisplay;
class QSlider;
class QLabel;
class QLineEdit;
class QComboBox;
class QButtonGroup;

// "Éditeur de vue" (interface v5, screen 6): zoom inside the picture and move
// the frame. The badge says whether the zoom is still lossless.
class ViewEditor : public QDialog {
	Q_OBJECT
public:
	ViewEditor(Studio *studio, int shot, QWidget *parent = nullptr);

private:
	void apply();
	void refreshBadge();

	Studio *m_studio;
	int m_shot;
	QSlider *m_zoom, *m_x, *m_y;
	QLabel *m_zoomLabel, *m_badge;
};

// "Composer un plan": duo side by side, picture in picture, or trio.
class ComposeDialog : public QDialog {
	Q_OBJECT
public:
	ComposeDialog(Studio *studio, QWidget *parent = nullptr);

private:
	void setKind(const QString &kind);
	void create();

	Studio *m_studio;
	QString m_kind = "duo";
	QVector<obs_source_t *> m_inputs; // distinct inputs of the régie (not owned)
	QVector<QComboBox *> m_slots;
	QVector<QLabel *> m_slotLabels;
	QLineEdit *m_name;
	QLabel *m_sketch;
};
