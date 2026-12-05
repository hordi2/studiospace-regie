#pragma once
#include <QDialog>
#include <QWidget>

class Montage;
class Broadcaster;
class SourceDisplay;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QListWidget;
class QProgressBar;
class QButtonGroup;

// The bar under the picture: whole file, kept passages (blue), cuts (red),
// régie markers, subtitles, playhead. Click or drag to move in the file.
class MontageTimeline : public QWidget {
	Q_OBJECT
public:
	explicit MontageTimeline(Montage *m, QWidget *parent = nullptr);
	void setPendingCut(qint64 ms) { m_pending = ms; update(); }
	QSize sizeHint() const override { return {800, 118}; }

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;

private:
	QRectF track() const;
	qint64 msAt(double x) const;
	double xAt(qint64 ms) const;
	Montage *m_m;
	qint64 m_pending = -1;
};

// "Studio de montage": open a recording, keep or cut passages, grade the
// colour, add a mask, export.
class MontageDialog : public QDialog {
	Q_OBJECT
public:
	MontageDialog(Broadcaster *broadcaster, QWidget *parent = nullptr);
	~MontageDialog() override;

protected:
	void keyPressEvent(QKeyEvent *e) override;

private:
	QWidget *colourTab();
	QWidget *maskTab();
	QWidget *cutsTab();
	void openFile(const QString &file);
	void browse();
	void refreshLibrary();
	void tick();
	void syncFromModel();
	void pushGrade();
	void markCut();
	void startExport();

	Broadcaster *m_b;
	Montage *m_m;
	SourceDisplay *m_view;
	MontageTimeline *m_line;
	QComboBox *m_library;
	QLabel *m_time, *m_kept, *m_empty, *m_exportInfo;
	QPushButton *m_play, *m_cutBtn, *m_export, *m_cancel;
	QComboBox *m_exportKind;
	QProgressBar *m_progress;
	QSlider *m_sl[6] = {};
	QSlider *m_lutAmount, *m_soft;
	QButtonGroup *m_looks, *m_masks;
	QLabel *m_lutName;
	QListWidget *m_cuts, *m_markers;
	QPushButton *m_import;
	qint64 m_cutStart = -1;
	bool m_syncing = false;
	QList<QWidget *> m_locked; // controls that would disturb a rendered export
};
