#pragma once
#include <QDialog>

class Vertical;
class Broadcaster;

// "Format vertical 9:16": switch it on, choose which part of the program the
// tall picture keeps, and see it live with its habillage.
class VerticalDialog : public QDialog {
	Q_OBJECT
public:
	VerticalDialog(Vertical *v, Broadcaster *b, QWidget *parent = nullptr);
};
