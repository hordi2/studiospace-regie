#pragma once
#include <QDialog>
#include <QImage>
#include <QVector>

class Habillage;
class Engine;
class Broadcaster;
class QVBoxLayout;
class QFormLayout;
class QFrame;
class QScrollArea;
class QLabel;
class QPushButton;
class QComboBox;
class QCheckBox;

// "Studio d'habillage": the list of graphics with their on-air switches, an
// editor, a live preview over the program, and the room projections.
class HabillageDialog : public QDialog {
	Q_OBJECT
public:
	HabillageDialog(Habillage *h, Engine *engine, Broadcaster *b, QWidget *parent = nullptr);
	// Tests: picture of the editor of graphic i, scrolled to the font settings.
	bool captureEditor(int i, const QString &file);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dropEvent(QDropEvent *e) override;

private:
	void rebuildRows();
	void refreshRows();
	void select(int i);
	void buildEditor();
	void addGraphic(int kind);
	void openLibrary();
	void pasteVerses();
	void importImages(const QStringList &files);
	void openProjection(int mode);

	Habillage *m_h;
	Engine *m_engine;
	Broadcaster *m_b;
	int m_selected = -1;

	struct Row {
		QFrame *frame;
		QLabel *kind, *title;
		QPushButton *air;
	};
	QVector<Row> m_rows;
	QVBoxLayout *m_rowsLayout = nullptr;
	QWidget *m_editorHost = nullptr;
	QScrollArea *m_editorScroll = nullptr;
	QFormLayout *m_form = nullptr;
	QLabel *m_editorTitle = nullptr;
	class PreviewPane *m_preview = nullptr;
	QComboBox *m_screens = nullptr;
	QCheckBox *m_fullScreen = nullptr;
};
