#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class Studio;
class Broadcaster;
class Habillage;

// A working mode of the régie: Studio, Église, Événement, Live, Panel, or one
// made by the team. All modes share the same look; a mode only changes the
// defaults: transition, screens, habillage shortcuts and live quality.
struct Mode {
	QString id;   // "studio", "eglise"… or "perso-<n>"
	QString name; // shown in the top bar
	QString description;
	bool builtin = false;

	QString transition = "studiospace_ruban";
	int durationMs = 800;
	QString screens = "un"; // "un" one screen, "deux" multiview on a 2nd screen, "multi" multiview
	bool logo = true;            // StudioSpace logo always on air
	bool liveTagWhenLive = true; // "En direct" tag while streaming
	QStringList quick;           // habillage kinds shown first in the régie
	int videoKbps = 6000;
};

class Modes : public QObject {
	Q_OBJECT
public:
	Modes(Studio *studio, Broadcaster *broadcaster, Habillage *habillage, QObject *parent = nullptr);

	static QVector<Mode> presets();
	static QString screensLabel(const QString &screens);

	const QVector<Mode> &list() const { return m_modes; }
	int currentIndex() const { return m_current; }
	const Mode &current() const { return m_modes[m_current]; }

	void apply(int i);           // makes it the current mode and applies it
	void update(int i, const Mode &m);
	int duplicate(int i);        // copy as a custom mode
	void remove(int i);          // custom modes only
	void reset(int i);           // preset back to its original settings

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void currentChanged();
	void changed();

private:
	void applyLiveTag();

	Studio *m_studio;
	Broadcaster *m_b;
	Habillage *m_h;
	QVector<Mode> m_modes;
	int m_current = 0;
};
