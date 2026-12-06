#pragma once
#include <QJSValue>
#include <QObject>
#include <QStringList>
#include <QVector>

class Studio;
class Habillage;
class Broadcaster;
class QJSEngine;
class QTimer;

// Scripts: small JavaScript files that drive the régie on their own — a
// countdown before the live, a camera tour, a graphic at a set time, a
// marker on every shot change. Each .js file of the scripts folder that is
// turned on runs in its own engine, with one object, `regie`.
class ScriptApi : public QObject {
	Q_OBJECT
public:
	ScriptApi(Studio *studio, Habillage *h, Broadcaster *b, QJSEngine *js, QObject *parent);
	~ScriptApi() override;

	// Shots (numbered from 1, like the keys 1 to 9).
	Q_INVOKABLE QStringList plans() const;
	Q_INVOKABLE int programme() const;
	Q_INVOKABLE int apercu() const;
	Q_INVOKABLE void choisir(int n);   // shot n in preview
	Q_INVOKABLE void plan(int n);      // shot n straight on air
	Q_INVOKABLE void cut();
	Q_INVOKABLE void enchainer();      // AUTO, with the current transition
	// Graphics (numbered from 1, as in the Habillage screen).
	Q_INVOKABLE QStringList graphiques() const;
	Q_INVOKABLE void afficher(int n);
	Q_INVOKABLE void retirer(int n);
	Q_INVOKABLE void texte(int n, const QString &text); // changes the text, live
	Q_INVOKABLE int nouveauTexte(const QString &text, const QString &place = "bc");
	// Live and recording.
	Q_INVOKABLE bool enDirect() const;
	Q_INVOKABLE bool enregistre() const;
	Q_INVOKABLE void enregistrer(bool on);
	Q_INVOKABLE void marqueur();
	// Time and events.
	Q_INVOKABLE int chaque(int ms, const QJSValue &fn); // returns an id
	Q_INVOKABLE int dans(int ms, const QJSValue &fn);
	Q_INVOKABLE void arreter(int id);
	Q_INVOKABLE void quandProgramme(const QJSValue &fn); // fn(n)
	Q_INVOKABLE void quandDirect(const QJSValue &fn);    // fn(true / false)
	Q_INVOKABLE void log(const QString &text);

signals:
	void logged(const QString &line);

private:
	void call(QJSValue fn, const QJSValueList &args = {});
	Studio *m_studio;
	Habillage *m_h;
	Broadcaster *m_b;
	QJSEngine *m_js;
	QVector<QTimer *> m_timers;
	QVector<QJSValue> m_onProgram, m_onLive;
	bool m_wasLive = false;
};

class ScriptHost : public QObject {
	Q_OBJECT
public:
	ScriptHost(Studio *studio, Habillage *h, Broadcaster *b, QObject *parent = nullptr);
	~ScriptHost() override;
	static QString folder();
	QStringList files() const;      // file names in the folder
	bool isOn(const QString &file) const;
	void setOn(const QString &file, bool on);
	void reload();                  // stops every script and starts the ones turned on
	QStringList logLines() const { return m_log; }
	// Runs one script text at once (tests): returns its error or "".
	QString runText(const QString &name, const QString &code);

signals:
	void logged(const QString &line);

private:
	void start(const QString &file);
	void stopAll();
	void addLog(const QString &line);
	Studio *m_studio;
	Habillage *m_h;
	Broadcaster *m_b;
	struct Running {
		QString file;
		QJSEngine *js;
		ScriptApi *api;
	};
	QVector<Running> m_running;
	QStringList m_log;
};
