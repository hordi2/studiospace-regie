#include "modes.h"
#include "ui/i18n.h"
#include "broadcaster.h"
#include "habillage.h"
#include "studio.h"
#include "autodirector.h"
#include "facetrack.h"
#include "subjecttrack.h"
#include "transcriber.h"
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
			   {"debitKbps", m.videoKbps},
			   {"realisateur", m.director},
			   {"planDeCoupeS", m.cutawayS},
			   {"sousTitres", m.subtitles},
			   {"enregistrerAvecDirect", m.autoRecord},
			   {"suivi", m.follow},
			   {"suiviCadrage", m.followFraming}};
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
	m.director = o["realisateur"].toString(m.director);
	m.cutawayS = o["planDeCoupeS"].toInt(m.cutawayS);
	m.subtitles = o["sousTitres"].toBool(m.subtitles);
	m.autoRecord = o["enregistrerAvecDirect"].toBool(m.autoRecord);
	m.follow = o["suivi"].toString(m.follow);
	m.followFraming = o["suiviCadrage"].toInt(m.followFraming);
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
	m.director = "normal";
	m.cutawayS = 0;
	m.subtitles = false;
	m.autoRecord = true;
	m.follow = "visages";
	m.followFraming = -1;
	list << m;

	m.id = "eglise";
	m.name = "Église";
	m.description = "Culte en direct : versets à l'antenne et en salle, fondus doux, réalisateur auto calme, sous-titres.";
	m.transition = "fade_transition";
	m.durationMs = 1200;
	m.screens = "deux";
	m.quick = {"verset", "soustitre", "nom", "logo"};
	m.videoKbps = 6000;
	m.director = "calme";
	m.cutawayS = 40;
	m.subtitles = true;
	m.autoRecord = true;
	m.follow = "personne";
	m.followFraming = 1; // the preacher, waist up
	list << m;

	m.id = "evenement";
	m.name = "Événement";
	m.description = "Concert, conférence, mariage : multiview complet, transitions Zoom, bandeau défilant.";
	m.transition = "studiospace_zoom";
	m.durationMs = 1000;
	m.screens = "multi";
	m.quick = {"nom", "defilant", "verset", "logo"};
	m.videoKbps = 9000;
	m.director = "manuel";
	m.cutawayS = 0;
	m.subtitles = false;
	m.autoRecord = true;
	m.follow = "personne";
	m.followFraming = 0; // the singer, head to toe
	list << m;

	m.id = "live";
	m.name = "Live";
	m.description = "Live réseaux sociaux : coupes rapides, réalisateur auto vif, étiquette direct, sous-titres.";
	m.transition = "slide_transition";
	m.durationMs = 500;
	m.screens = "un";
	m.quick = {"direct", "soustitre", "defilant", "nom"};
	m.videoKbps = 6000;
	m.director = "vif";
	m.cutawayS = 0;
	m.subtitles = true;
	m.autoRecord = false;
	m.follow = "garder";
	m.followFraming = -1;
	list << m;

	m.id = "panel";
	m.name = "Panel";
	m.description = "Débat à plusieurs voix : la caméra suit qui parle, plans de coupe, sous-titres, multiview à côté.";
	m.transition = "fade_transition";
	m.durationMs = 600;
	m.screens = "deux";
	m.quick = {"nom", "soustitre", "logo", "direct"};
	m.videoKbps = 6000;
	m.director = "normal";
	m.cutawayS = 25;
	m.subtitles = true;
	m.autoRecord = true;
	m.follow = "visages";
	m.followFraming = -1;
	list << m;
	return list;
}

QString Modes::followLabel(const QString &follow)
{
	if (follow == "non")
		return T("Sans suivi");
	if (follow == "visages")
		return T("Suivre les visages");
	if (follow == "personne")
		return T("Suivre une personne");
	return T("Suivi : ne pas changer");
}

void Modes::setTrackers(FaceTracker *faces, SubjectTracker *subjects)
{
	m_faces = faces;
	m_subjects = subjects;
}

QString Modes::directorLabel(const QString &director)
{
	if (director == "calme")
		return T("Réalisateur auto · calme");
	if (director == "normal")
		return T("Réalisateur auto · normal");
	if (director == "vif")
		return T("Réalisateur auto · vif");
	return T("Réalisation à la main");
}

void Modes::setAi(AutoDirector *director, Transcriber *transcriber)
{
	m_director = director;
	m_transcriber = transcriber;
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
	connect(m_b, &Broadcaster::stateChanged, this, [this] {
		applyLiveTag();
		// The live just started: record it too when the mode says so.
		if (m_b->streaming() && !m_wasStreaming && current().autoRecord && !m_b->recording())
			m_b->startRecording();
		m_wasStreaming = m_b->streaming();
	});
}

void Modes::apply(int i)
{
	if (i < 0 || i >= m_modes.size())
		return;
	m_current = i;
	applyLook(m_modes[i]);
	applyAi(m_modes[i]);
	emit currentChanged();
	emit changed();
}

void Modes::applyLook(const Mode &m)
{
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
}

void Modes::applyAi(const Mode &m)
{
	QStringList done;
	if (m_director) {
		if (m.director == "manuel") {
			if (m_director->enabled()) {
				m_director->setEnabled(false);
				done << T("réalisation à la main");
			}
		} else {
			AutoDirector::applyPace(m_director->rules(), m.director);
			m_director->rules().cutawayMs = m.cutawayS * 1000;
			if (m_director->rules().voiceShot.isEmpty())
				m_director->autoPair(); // voices and shots of the same name
			m_director->rulesChanged();
			if (!m_director->rules().voiceShot.isEmpty()) {
				m_director->setEnabled(true);
				done << directorLabel(m.director);
			} else {
				done << T("réalisateur auto : associez les voix aux plans (Règles)");
			}
		}
	}
	if (m_transcriber) {
		if (m.subtitles && !m_transcriber->running()) {
			if (Transcriber::builtIn() && m_transcriber->modelReady() && m_transcriber->start())
				done << T("sous-titres lancés");
			else if (Transcriber::builtIn())
				done << T("sous-titres : téléchargez le modèle (touche S)");
		} else if (!m.subtitles && m_transcriber->running()) {
			m_transcriber->stop();
			done << T("sous-titres arrêtés");
		}
	}
	if (m.follow != "garder") {
		if (m_faces)
			m_faces->setEnabled(m.follow == "visages");
		if (m_subjects) {
			m_subjects->setEnabled(m.follow == "personne");
			if (m.follow == "personne" && m.followFraming >= 0)
				m_subjects->setFramingAll(m.followFraming);
		}
		done << (m.follow == "personne" && m.followFraming >= 0
				 ? followLabel(m.follow) + " · " + SubjectTracker::framingLabel(m.followFraming)
				 : followLabel(m.follow));
	}
	if (!done.isEmpty())
		emit aiApplied(done.join(" · "));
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
	const Mode before = m_modes[i];
	m_modes[i] = copy;
	if (i == m_current) {
		applyLook(copy);
		if (before.director != copy.director || before.cutawayS != copy.cutawayS || before.subtitles != copy.subtitles ||
		    before.follow != copy.follow || before.followFraming != copy.followFraming)
			applyAi(copy);
		emit currentChanged();
	}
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
