#pragma once
#include <QDialog>
#include <QImage>
#include <QVector>

class Studio;
class QGridLayout;
class QLabel;
class QLineEdit;
class QSlider;
class QPushButton;
class TransitionCard;

// "Transitions": every way to go from one scene to the next, in one place,
// each with a moving preview (A → B), grouped by family: essentials,
// StudioSpace's own, movement (slides, swipes) and shapes (32 wipes).
// Pick one, set its length, use it for the whole régie or only to arrive on
// one scene.
class TransitionsDialog : public QDialog {
	Q_OBJECT
public:
	// shot >= 0: also offers "only for this scene".
	TransitionsDialog(Studio *studio, int shot = -1, QWidget *parent = nullptr);
	bool capture(const QString &file); // image of the panel (previews for the team)

private:
	void rebuild();
	void choose(const QString &key);
	bool ensureStinger(const QString &key);

	Studio *m_studio;
	int m_shot;
	QString m_family, m_selected;
	QLineEdit *m_search;
	QGridLayout *m_grid;
	QVector<TransitionCard *> m_cards;
	QVector<QPushButton *> m_chips;
	QLabel *m_current, *m_choice, *m_msLabel;
	QSlider *m_ms;
	QPushButton *m_forScene;
};
