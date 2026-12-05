#pragma once
#include <QMainWindow>

class Engine;
class QLabel;
class QSpinBox;

// First régie window: program preview + live engine measurements.
class MainWindow : public QMainWindow {
	Q_OBJECT
public:
	explicit MainWindow(Engine *engine, QWidget *parent = nullptr);

private:
	void refresh();
	Engine *m_engine;
	QLabel *m_stats;
	QSpinBox *m_count;
};
