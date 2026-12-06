#include "scripts.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "habillage.h"
#include "studio.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJSEngine>
#include <QTimer>

// --- API ---------------------------------------------------------------------

ScriptApi::ScriptApi(Studio *studio, Habillage *h, Broadcaster *b, QJSEngine *js, QObject *parent)
	: QObject(parent), m_studio(studio), m_h(h), m_b(b), m_js(js)
{
	connect(studio, &Studio::programChanged, this, [this](int i) {
		for (const QJSValue &f : m_onProgram)
			call(f, {i + 1});
	});
	connect(b, &Broadcaster::stateChanged, this, [this] {
		if (m_b->streaming() == m_wasLive)
			return;
		m_wasLive = m_b->streaming();
		for (const QJSValue &f : m_onLive)
			call(f, {m_wasLive});
	});
	m_wasLive = b->streaming();
}

ScriptApi::~ScriptApi() { qDeleteAll(m_timers); }

void ScriptApi::call(QJSValue fn, const QJSValueList &args)
{
	if (!fn.isCallable())
		return;
	const QJSValue r = fn.call(args);
	if (r.isError())
		log(QString("erreur ligne %1 : %2").arg(r.property("lineNumber").toInt()).arg(r.toString()));
}

QStringList ScriptApi::plans() const
{
	QStringList out;
	for (const Shot &s : m_studio->shots())
		out << s.name;
	return out;
}
int ScriptApi::programme() const { return m_studio->program() + 1; }
int ScriptApi::apercu() const { return m_studio->preview() + 1; }
void ScriptApi::choisir(int n)
{
	if (n >= 1 && n <= m_studio->shots().size())
		m_studio->setPreview(n - 1);
}
void ScriptApi::plan(int n)
{
	if (n >= 1 && n <= m_studio->shots().size()) {
		m_studio->setPreview(n - 1);
		m_studio->cut();
	}
}
void ScriptApi::cut() { m_studio->cut(); }
void ScriptApi::enchainer() { m_studio->autoTransition(); }

QStringList ScriptApi::graphiques() const
{
	QStringList out;
	for (const Graphic &g : m_h->graphics())
		out << (g.kind == GraphicKind::Subtitle || g.kind == GraphicKind::Text ? g.text : g.title);
	return out;
}
void ScriptApi::afficher(int n) { m_h->setOnAir(n - 1, true); }
void ScriptApi::retirer(int n) { m_h->setOnAir(n - 1, false); }
void ScriptApi::texte(int n, const QString &text)
{
	if (n < 1 || n > m_h->graphics().size())
		return;
	Graphic g = m_h->graphics()[n - 1];
	if (g.kind == GraphicKind::Subtitle || g.kind == GraphicKind::Text || g.kind == GraphicKind::Ticker ||
	    g.kind == GraphicKind::Verse)
		g.text = text;
	else
		g.title = text;
	m_h->update(n - 1, g);
}
int ScriptApi::nouveauTexte(const QString &text, const QString &place)
{
	Graphic g = Habillage::example(GraphicKind::Text);
	g.text = text;
	g.place = place;
	return m_h->add(g) + 1;
}

bool ScriptApi::enDirect() const { return m_b->streaming(); }
bool ScriptApi::enregistre() const { return m_b->recording(); }
void ScriptApi::enregistrer(bool on)
{
	if (on && !m_b->recording())
		m_b->startRecording();
	else if (!on && m_b->recording())
		m_b->stopRecording();
}
void ScriptApi::marqueur() { m_studio->addMarker(Marker::Highlight); }

int ScriptApi::chaque(int ms, const QJSValue &fn)
{
	auto *t = new QTimer;
	t->setInterval(std::max(50, ms));
	connect(t, &QTimer::timeout, this, [this, fn] { call(fn); });
	t->start();
	m_timers.append(t);
	return int(m_timers.size());
}
int ScriptApi::dans(int ms, const QJSValue &fn)
{
	auto *t = new QTimer;
	t->setSingleShot(true);
	t->setInterval(std::max(0, ms));
	connect(t, &QTimer::timeout, this, [this, fn] { call(fn); });
	t->start();
	m_timers.append(t);
	return int(m_timers.size());
}
void ScriptApi::arreter(int id)
{
	if (id >= 1 && id <= m_timers.size())
		m_timers[id - 1]->stop();
}
void ScriptApi::quandProgramme(const QJSValue &fn) { m_onProgram.append(fn); }
void ScriptApi::quandDirect(const QJSValue &fn) { m_onLive.append(fn); }
void ScriptApi::log(const QString &text) { emit logged(text); }

// --- Host ----------------------------------------------------------------------

ScriptHost::ScriptHost(Studio *studio, Habillage *h, Broadcaster *b, QObject *parent)
	: QObject(parent), m_studio(studio), m_h(h), m_b(b)
{
	const QString dir = folder();
	if (!QDir(dir).exists()) {
		QDir().mkpath(dir);
		// Two examples to start from (turned off).
		for (const char *name : {"minuteur.js", "tour-des-cameras.js"}) {
			QFile in(QString(":/scripts/") + name), out(dir + "/" + name);
			if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly))
				out.write(in.readAll());
		}
	}
	reload();
}

ScriptHost::~ScriptHost() { stopAll(); }

QString ScriptHost::folder() { return appsettings::folder() + "/scripts"; }

QStringList ScriptHost::files() const
{
	return QDir(folder()).entryList({"*.js"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
}

bool ScriptHost::isOn(const QString &file) const
{
	return appsettings::get("scripts/actifs").toStringList().contains(file);
}

void ScriptHost::setOn(const QString &file, bool on)
{
	QStringList list = appsettings::get("scripts/actifs").toStringList();
	list.removeAll(file);
	if (on)
		list << file;
	appsettings::set("scripts/actifs", list);
	reload();
}

void ScriptHost::addLog(const QString &line)
{
	const QString l = QTime::currentTime().toString("HH:mm:ss") + "  " + line;
	m_log << l;
	if (m_log.size() > 300)
		m_log.removeFirst();
	emit logged(l);
}

void ScriptHost::stopAll()
{
	for (Running &r : m_running) {
		delete r.api;
		delete r.js;
	}
	m_running.clear();
}

void ScriptHost::reload()
{
	stopAll();
	for (const QString &f : files())
		if (isOn(f))
			start(f);
}

QString ScriptHost::runText(const QString &name, const QString &code)
{
	auto *js = new QJSEngine;
	js->installExtensions(QJSEngine::ConsoleExtension);
	auto *api = new ScriptApi(m_studio, m_h, m_b, js, nullptr);
	connect(api, &ScriptApi::logged, this, [this, name](const QString &t) { addLog(name + " · " + t); });
	js->globalObject().setProperty("regie", js->newQObject(api));
	js->setObjectOwnership(api, QJSEngine::CppOwnership);
	const QJSValue r = js->evaluate(code, name);
	m_running.append({name, js, api});
	if (r.isError()) {
		const QString e = QString("%1 · erreur ligne %2 : %3").arg(name).arg(r.property("lineNumber").toInt()).arg(r.toString());
		addLog(e);
		return e;
	}
	addLog(name + " · démarré");
	return {};
}

void ScriptHost::start(const QString &file)
{
	QFile f(folder() + "/" + file);
	if (!f.open(QIODevice::ReadOnly)) {
		addLog(file + " · illisible");
		return;
	}
	runText(file, QString::fromUtf8(f.readAll()));
}
