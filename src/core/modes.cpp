#include "modes.h"
#include "ui/i18n.h"
#include "broadcaster.h"
#include "habillage.h"
#include "studio.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QJsonObject toJson(const Mode &m)
{
	return QJsonObject{{"id", m.id},
			   {"nom", m.name},
			   {"description", m.description},
			   {"transition", m.transition},
			   {"dureeMs", m.durationMs},
			   {"ecrans", m.screens},
			   {"logo", m.logo},
			   {"etiquetteDirect", m.liveTagWhenLive},
			   {"raccourcis", QJsonArray::fromStringList(m.quick)},
			   {"debitKbps", m.videoKbps}};
}

Mode fromJson(const QJsonObject &o, Mode m)
{
	m.id = o["id"].toString(m.id);
	m.name = o["nom"].toString(m.name);
	m.description = o["description"].toString(m.description);
	m.transition = o["transition"].toString(m.transition);
	m.durationMs = o["dureeMs"].toInt(m.durationMs);
	m.screens = o["ecrans"].toString(m.screens);
	m.logo = o["logo"].toBool(m.logo);
	m.liveTagWhenLive = o["etiquetteDirect"].toBool(m.liveTagWhenLive);
	if (o.contains("raccourcis")) {
		m.quick.clear();
		for (const QJsonValue &v : o["raccourcis"].toArray())
			m.quick << v.toString();
	}
	m.videoKbps = o["debitKbps"].toInt(m.videoKbps);
	return m;
}

} // namespace

QVector<Mode> Modes::presets()
{
	QVector<Mode> list;
	Mode m;
	m.builtin = true;

	m.id = "studio";
	m.name = "Studio";
	m.description = "Podcast et émission en plateau : bandeaux nom, logo, transitions Ruban.";
	m.transition = "studiospace_ruban";
	m.durationMs = 800;
	m.screens = "un";
	m.quick = {"nom", "logo", "direct", "soustitre"};
	m.videoKbps = 6000;
	list << m;

	m.id = "eglise";
	m.name = "Église";
	m.description = "Culte en direct : versets à l'antenne et en salle, fondus doux, multiview sur le 2e écran.";
	m.transition = "fade_transition";
	m.durationMs = 1200;
	m.screens = "deux";
	m.quick = {"verset", "soustitre", "nom", "logo"};
	m.videoKbps = 6000;
	list << m;

	m.id = "evenement";
	m.name = "Événement";
	m.description = "Concert, conférence, mariage : multiview complet, transitions Zoom, bandeau défilant.";
	m.transition = "studiospace_zoom";
	m.durationMs = 1000;
	m.screens = "multi";
	m.quick = {"nom", "defilant", "verset", "logo"};
	m.videoKbps = 9000;
	list << m;

	m.id = "live";
	m.name = "Live";
	m.description = "Live réseaux sociaux : coupes rapides, étiquette direct, sous-titres.";
	m.transition = "slide_transition";
	m.durationMs = 500;
	m.screens = "un";
	m.quick = {"direct", "soustitre", "defilant", "nom"};
	m.videoKbps = 6000;
	list << m;

	m.id = "panel";
	m.name = "Panel";
	m.description = "Débat à plusieurs voix : un bandeau par intervenant, plans composés, multiview à côté.";
	m.transition = "fade_transition";
	m.durationMs = 600;
	m.screens = "deux";
	m.quick = {"nom", "soustitre", "logo", "direct"};
	m.videoKbps = 6000;
	list << m;
	return list;
}

QString Modes::screensLabel(const QString &screens)
{
	if (screens == "deux")
		return T("Deux écrans · multiview sur le 2e");
	if (screens == "multi")
		return T("Multiview complet");
	return T("Un écran");
}

Modes::Modes(Studio *studio, Broadcaster *broadcaster, Habillage *habillage, QObject *parent)
	: QObject(parent), m_studio(studio), m_b(broadcaster), m_h(habillage), m_modes(presets())
{
	connect(m_b, &Broadcaster::stateChanged, this, &Modes::applyLiveTag);
}

void Modes::apply(int i)
{
	if (i < 0 || i >= m_modes.size())
		return;
	m_current = i;
	const Mode &m = m_modes[i];
	m_studio->setTransition(m.transition);
	m_studio->setDurationMs(m.durationMs);
	if (!m_b->streaming())
		m_b->setVideoKbps(m.videoKbps);
	for (int g = 0; g < m_h->graphics().size(); ++g)
		if (m_h->graphics()[g].kind == GraphicKind::Logo) {
			m_h->setOnAir(g, m.logo);
			break;
		}
	applyLiveTag();
	emit currentChanged();
	emit changed();
}

void Modes::applyLiveTag()
{
	if (!current().liveTagWhenLive)
		return;
	for (int g = 0; g < m_h->graphics().size(); ++g)
		if (m_h->graphics()[g].kind == GraphicKind::LiveTag) {
			m_h->setOnAir(g, m_b->streaming());
			break;
		}
}

void Modes::update(int i, const Mode &m)
{
	if (i < 0 || i >= m_modes.size())
		return;
	Mode copy = m;
	copy.id = m_modes[i].id;
	copy.builtin = m_modes[i].builtin;
	m_modes[i] = copy;
	if (i == m_current)
		apply(i);
	else
		emit changed();
}

int Modes::duplicate(int i)
{
	if (i < 0 || i >= m_modes.size())
		return -1;
	Mode m = m_modes[i];
	m.builtin = false;
	int n = 1;
	auto taken = [this](const QString &id) {
		for (const Mode &x : m_modes)
			if (x.id == id)
				return true;
		return false;
	};
	while (taken(QString("perso-%1").arg(n)))
		++n;
	m.id = QString("perso-%1").arg(n);
	m.name = m_modes[i].name + " (copie)";
	m_modes.append(m);
	emit changed();
	return int(m_modes.size()) - 1;
}

void Modes::remove(int i)
{
	if (i < 0 || i >= m_modes.size() || m_modes[i].builtin)
		return;
	m_modes.removeAt(i);
	if (m_current >= m_modes.size() || m_current == i)
		apply(0);
	else if (m_current > i)
		--m_current;
	emit changed();
}

void Modes::reset(int i)
{
	if (i < 0 || i >= m_modes.size() || !m_modes[i].builtin)
		return;
	for (const Mode &p : presets())
		if (p.id == m_modes[i].id)
			update(i, p);
}

bool Modes::save(const QString &path) const
{
	QJsonArray list;
	for (const Mode &m : m_modes)
		list.append(toJson(m));
	QJsonObject root{{"version", 1}, {"courant", m_modes[m_current].id}, {"modes", list}};
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(root).toJson());
	return true;
}

bool Modes::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
	QVector<Mode> list = presets();
	for (const QJsonValue &v : root["modes"].toArray()) {
		const QJsonObject o = v.toObject();
		const QString id = o["id"].toString();
		bool found = false;
		for (Mode &p : list)
			if (p.id == id) { // a preset the team edited
				p = fromJson(o, p);
				found = true;
			}
		if (!found && !id.isEmpty()) {
			Mode m = fromJson(o, Mode());
			m.builtin = false;
			list << m;
		}
	}
	m_modes = list;
	m_current = 0;
	const QString cur = root["courant"].toString();
	for (int i = 0; i < m_modes.size(); ++i)
		if (m_modes[i].id == cur)
			m_current = i;
	return true;
}
