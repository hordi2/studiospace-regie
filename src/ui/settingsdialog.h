#pragma once
#include <QDialog>

class Engine;

// "Réglages": language, picture format, phones, and the keyboard shortcuts.
class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	explicit SettingsDialog(Engine *engine, QWidget *parent = nullptr);
};
