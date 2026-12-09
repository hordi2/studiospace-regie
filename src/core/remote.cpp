#include "remote.h"
#include "camlook.h"
#include "cinelut.h"
#include "levelwatch.h"
#include "camcontrol.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "habillage.h"
#include "studio.h"
#include "audiomixer.h"
#include "autodirector.h"
#include "engine.h"
#include "ptz.h"
#include "remotelink.h"
#include <obs.h>
#include <QBuffer>
#include <QImage>
#include <atomic>
#include <cmath>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

Remote::Remote(Studio *studio, Habillage *habillage, Broadcaster *broadcaster, QObject *parent)
	: QTcpServer(parent), m_studio(studio), m_h(habillage), m_b(broadcaster)
{
	m_pin = appsettings::get("telecommande/code").toString();
	if (m_pin.size() != 4)
		newPin();
	if (appsettings::get("telecommande/active", false).toBool())
		setEnabled(true);
	m_link = new RemoteLink(this, this);
}

// One sound strip listened to for the phone's meters (level in dBFS).
struct Remote::Tap {
	obs_source_t *source = nullptr;
	obs_volmeter_t *meter = nullptr;
	std::atomic<float> db{-100.0f};
	LevelWatch watch; // too low / too loud
};

Remote::~Remote()
{
	for (Tap *t : m_taps) {
		obs_volmeter_remove_callback(t->meter, &Remote::onLevels, t);
		obs_volmeter_destroy(t->meter);
		delete t;
	}
}

void Remote::onLevels(void *data, const float *, const float *peak, const float *)
{
	auto *t = static_cast<Tap *>(data);
	float p = -100.0f;
	for (int i = 0; i < MAX_AUDIO_CHANNELS; ++i)
		if (std::isfinite(peak[i]))
			p = std::max(p, peak[i]);
	t->db.store(p);
	t->watch.feed(p);
}

// Keeps one meter per strip of the console, in the same order.
void Remote::syncLevels()
{
	if (!m_mixer)
		return;
	const auto strips = m_mixer->strips();
	bool same = strips.size() == m_taps.size();
	for (int i = 0; same && i < strips.size(); ++i)
		same = strips[i].source == m_taps[i]->source;
	if (same)
		return;
	for (Tap *t : m_taps) {
		obs_volmeter_remove_callback(t->meter, &Remote::onLevels, t);
		obs_volmeter_destroy(t->meter);
		delete t;
	}
	m_taps.clear();
	for (const auto &st : strips) {
		auto *t = new Tap;
		t->source = st.source;
		t->meter = obs_volmeter_create(OBS_FADER_LOG);
		obs_volmeter_attach_source(t->meter, st.source);
		obs_volmeter_add_callback(t->meter, &Remote::onLevels, t);
		m_taps.append(t);
	}
}

QByteArray Remote::picture(int n, int width)
{
	if (!m_engine)
		return {};
	width = std::clamp(width, 160, 960);
	const int height = width * 9 / 16;
	QImage img;
	if (n == 0) {
		img = m_engine->grabProgram(false, uint32_t(width), uint32_t(height));
	} else if (n >= 1 && n <= m_studio->shots().size()) {
		obs_source_t *src = obs_scene_get_source(m_studio->shots()[n - 1].scene);
		img = m_engine->grabSource(src, width, height, true);
	}
	if (img.isNull())
		return {};
	QByteArray out;
	QBuffer buf(&out);
	buf.open(QIODevice::WriteOnly);
	img.convertToFormat(QImage::Format_RGB888).save(&buf, "JPG", 72);
	return out;
}

void Remote::newPin()
{
	m_pin = QString("%1").arg(QRandomGenerator::global()->bounded(10000), 4, 10, QChar('0'));
	appsettings::set("telecommande/code", m_pin);
}

bool Remote::setEnabled(bool on, QString *why)
{
	if (!on) {
		close();
		appsettings::set("telecommande/active", false);
		return true;
	}
	if (!isListening() && !listen(QHostAddress::AnyIPv4, kPort)) {
		if (why)
			*why = errorString();
		return false;
	}
	appsettings::set("telecommande/active", true);
	return true;
}

QString Remote::url() const
{
	QString ip = "127.0.0.1";
	for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
		if (!(i.flags() & QNetworkInterface::IsUp) || (i.flags() & QNetworkInterface::IsLoopBack))
			continue;
		for (const QNetworkAddressEntry &e : i.addressEntries())
			if (e.ip().protocol() == QAbstractSocket::IPv4Protocol) {
				ip = e.ip().toString();
				break;
			}
		if (ip != "127.0.0.1")
			break;
	}
	return QString("http://%1:%2/?pin=%3").arg(ip).arg(kPort).arg(m_pin);
}

void Remote::incomingConnection(qintptr fd)
{
	auto *s = new QTcpSocket(this);
	s->setSocketDescriptor(fd);
	connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
	QTimer::singleShot(10000, s, [s] { s->abort(); }); // no idle connections
	connect(s, &QTcpSocket::readyRead, s, [this, s] {
		const QByteArray head = s->peek(8192);
		const int end = head.indexOf("\r\n\r\n");
		if (end < 0)
			return;
		s->readAll();
		const QList<QByteArray> first = head.left(head.indexOf('\n')).trimmed().split(' ');
		const QUrl u(QString::fromLatin1(first.value(1)));
		int code = 200;
		const QString method = QString::fromLatin1(first.value(0));
		QByteArray type = "application/json";
		QByteArray body;
		if (method == "GET" && (u.path() == "/" || u.path() == "/index.html")) {
			QFile f(":/remote/index.html");
			f.open(QIODevice::ReadOnly);
			body = f.readAll();
			type = "text/html; charset=utf-8";
		} else if (method == "GET" && u.path().startsWith("/api/image/")) {
			const QUrlQuery q(u);
			if (q.queryItemValue("pin") != m_pin) {
				code = 403;
				body = R"({"erreur":"code"})";
			} else {
				const QString which = u.path().section('/', 3, 3);
				body = picture(which == "programme" ? 0 : which.toInt(), q.queryItemValue("l").toInt());
				if (body.isEmpty()) {
					code = 404;
					body = R"({"erreur":"image"})";
				} else {
					type = "image/jpeg";
				}
			}
		} else {
			body = handle(method, u.path(), QUrlQuery(u).queryItemValue("pin"), &code);
		}
		QByteArray h = "HTTP/1.1 " + QByteArray::number(code) + (code < 300 ? " OK" : " Error") + "\r\n";
		h += "Content-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
		h += "Access-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
		s->write(h + body);
		s->disconnectFromHost();
	});
}

QByteArray Remote::state()
{
	syncLevels();
	// Who is speaking: a voice above the director's threshold lights the shot it is paired with
	// (director rules, else a strip with the shot's name, else the shot's own sound).
	QHash<QString, float> loudest; // shot name → level
	if (m_mixer) {
		const float thr = m_director ? m_director->rules().thresholdDb : -38.0f;
		const auto strips = m_mixer->strips();
		for (int i = 0; i < strips.size() && i < m_taps.size(); ++i) {
			const float lvl = m_taps[i]->db.load();
			if (lvl < thr || obs_source_muted(strips[i].source) || AudioMixer::volumeDb(strips[i].source) < -50)
				continue;
			QString shot = m_director ? m_director->rules().voiceShot.value(strips[i].name) : QString();
			if (shot.isEmpty())
				shot = strips[i].name;
			loudest[shot] = std::max(loudest.value(shot, -100.0f), lvl);
		}
	}
	QJsonArray shots;
	for (const Shot &sh : m_studio->shots())
		shots.append(QJsonObject{{"nom", sh.name},
					 {"sous", sh.subtitle},
					 {"ptz", Ptz::controllable(sh.input)},
					 {"parle", loudest.contains(sh.name)}});
	QJsonArray sound;
	if (m_mixer) {
		const auto strips = m_mixer->strips();
		for (int i = 0; i < strips.size(); ++i) {
			const float lvl = i < m_taps.size() ? m_taps[i]->db.load() : -100.0f;
			sound.append(QJsonObject{{"nom", strips[i].name},
						 {"type", strips[i].kind},
						 {"db", std::round(double(AudioMixer::volumeDb(strips[i].source)) * 10) / 10},
						 {"muet", obs_source_muted(strips[i].source)},
						 {"niveau", std::round(double(std::max(lvl, -60.0f)) * 10) / 10},
						 {"alerte", i < m_taps.size() ? QString(m_taps[i]->watch.state() == LevelWatch::High ? "fort"
								 : m_taps[i]->watch.state() == LevelWatch::Low ? "bas" : "") : QString()}});
		}
	}
	// Cinema cameras driven over the network (one entry per camera, with its first shot).
	QJsonArray cams;
	{
		QList<CameraLink *> seen;
		const auto &all = m_studio->shots();
		for (int i = 0; i < all.size(); ++i) {
			CameraLink *l = camcontrol::link(all[i].input);
			if (!l || seen.contains(l))
				continue;
			seen << l;
			const CamState &c = l->state();
			auto ints = [](const QList<int> &v) { QJsonArray a; for (int x : v) a.append(x); return a; };
			auto dbls = [](const QList<double> &v) { QJsonArray a; for (double x : v) a.append(x); return a; };
			cams.append(QJsonObject{{"plan", i + 1}, {"nom", all[i].name}, {"marque", CameraLink::brandLabel(l->brand())},
						{"enLigne", c.online}, {"message", c.message}, {"modele", c.product},
						{"iso", c.iso}, {"isos", ints(c.isos)}, {"gain", c.gain}, {"gains", ints(c.gains)},
						{"angle", c.shutterAngleMode}, {"obturateur", c.shutterAngleMode ? c.shutterAngle : double(c.shutterSpeed)},
						{"angles", dbls(c.angles)}, {"vitesses", ints(c.speeds)},
						{"iris", c.iris}, {"irisPilotable", c.irisControllable},
						{"balance", c.whiteBalance}, {"teinte", c.tint}, {"nd", c.nd}, {"nds", dbls(c.nds)},
						{"af", c.focusControllable}, {"lut", c.lut}, {"rec", c.recording}, {"tc", c.timecode},
						{"carte", c.card}, {"reste", camcontrol::remaining(c.remainingS)}, {"resteS", c.remainingS},
						{"batterie", c.batteryPct}, {"alim", c.power},
						{"look", camlook::current(all[i].input)}, {"lookNom", camlook::label(camlook::current(all[i].input))}});
		}
	}
	QJsonArray gfx;
	for (const Graphic &g : m_h->graphics()) {
		QString name = g.kind == GraphicKind::Subtitle || g.kind == GraphicKind::Text ? g.text : g.title;
		if (name.isEmpty())
			name = Habillage::kindLabel(g.kind);
		gfx.append(QJsonObject{{"nom", name.section('\n', 0, 0).left(40)},
				       {"type", Habillage::kindLabel(g.kind)},
				       {"antenne", g.onAir}});
	}
	return QJsonDocument(QJsonObject{{"programme", m_studio->program()},
					 {"apercu", m_studio->preview()},
					 {"plans", shots},
					 {"graphiques", gfx},
					 {"son", sound},
					 {"cameras", cams},
					 {"preglages", [] {
						  QJsonArray a;
						  for (const auto &pr : camcontrol::presets())
							  a.append(pr.name);
						  return a;
					  }()},
					 {"looks", [] {
						  QJsonArray a;
						  for (const auto &l : cinelut::looks())
							  a.append(QJsonObject{{"id", l.id}, {"nom", camlook::label(l.id)}});
						  return a;
					  }()},
					 {"general", m_mixer ? std::round(double(std::max(m_mixer->masterPeakDb(), -60.0f)) * 10) / 10 : -60.0},
					 {"direct", m_b->streaming()},
					 {"enregistrement", m_b->recording()},
					 {"realisateur", m_director && m_director->enabled()},
					 {"realisateurPret", m_director && !m_director->rules().voiceShot.isEmpty()},
					 {"maintien", m_director ? m_director->rules().minShotMs / 1000 : 3}})
		.toJson(QJsonDocument::Compact);
}

QByteArray Remote::handle(const QString &method, const QString &path, const QString &pin, int *code)
{
	*code = 200;
	if (method != "GET" && method != "POST") {
		*code = 405;
		return R"({"erreur":"méthode"})";
	}
	if (pin != m_pin) {
		*code = 403;
		return R"({"erreur":"code"})";
	}
	const QStringList p = path.split('/', Qt::SkipEmptyParts);
	if (p.value(0) != "api") {
		*code = 404;
		return R"({"erreur":"introuvable"})";
	}
	const QString a = p.value(1);
	bool ok = true;
	const int n = p.value(2).toInt(&ok);
	const int count = int(m_studio->shots().size());
	if (a == "etat") {
	} else if (a == "apercu" && ok && n >= 1 && n <= count) {
		m_studio->setPreview(n - 1);
	} else if (a == "plan" && ok && n >= 1 && n <= count) { // straight on air
		m_studio->setPreview(n - 1);
		m_studio->cut();
	} else if (a == "realisateur" && m_director && (p.value(2) == "on" || p.value(2) == "off")) {
		m_director->setEnabled(p.value(2) == "on" && !m_director->rules().voiceShot.isEmpty());
	} else if (a == "maintien" && m_director && ok && n >= 1 && n <= 30) { // seconds
		m_director->rules().minShotMs = n * 1000;
		m_director->rulesChanged();
		emit m_director->stateChanged();
	} else if (a == "camera" && ok && n >= 1 && n <= count) { // /api/camera/<shot>/<what>/<value>
		CameraLink *l = camcontrol::link(m_studio->shots()[n - 1].input);
		const QString what = p.value(3);
		bool good = false;
		const double v = p.value(4).toDouble(&good);
		if (!l) {
			*code = 404;
			return R"({"erreur":"camera"})";
		}
		if (what == "rec")
			l->record(p.value(4) == "on" ? true : p.value(4) == "off" ? false : !l->state().recording);
		else if (what == "af")
			l->autoFocus();
		else if (what == "balanceauto")
			l->autoWhiteBalance();
		else if (what == "preglage" || what == "preglageTous") { // index in "preglages"
			const auto list = camcontrol::presets();
			const int i = p.value(4).toInt();
			if (i < 0 || i >= list.size()) {
				*code = 400;
				return R"({"erreur":"preglage"})";
			}
			if (what == "preglage") {
				camcontrol::applyPreset(l, list[i]);
			} else {
				QList<CameraLink *> done;
				for (const Shot &shot : m_studio->shots()) {
					if (!shot.input || camcontrol::address(shot.input).brand.isEmpty())
						continue;
					CameraLink *c = camcontrol::link(shot.input);
					if (c && !done.contains(c)) {
						done << c;
						camcontrol::applyPreset(c, list[i]);
					}
				}
			}
		}
		else if (what == "look" || what == "lookTous") { // index in "looks", -1 = none
			const auto looks = cinelut::looks();
			const int i = p.value(4).toInt(&good);
			if (!good || i < -1 || i >= looks.size()) {
				*code = 400;
				return R"({"erreur":"look"})";
			}
			const QString id = i < 0 ? QString() : looks[i].id;
			if (what == "look")
				camlook::set(m_studio->shots()[n - 1].input, id);
			else
				for (const Shot &shot : m_studio->shots())
					if (shot.input)
						camlook::set(shot.input, id);
		}
		else if (what == "lut")
			l->set("lut", p.value(4) == "on" ? true : p.value(4) == "off" ? false : !l->state().lut);
		else if (good && (what == "iso" || what == "gain" || what == "wb" || what == "tint" || what == "nd" || what == "irisStep" ||
				  what == "shutterAngle" || what == "shutterSpeed" || what == "iris"))
			l->set(what, v);
		else {
			*code = 400;
			return R"({"erreur":"camera"})";
		}
	} else if (a == "cut") {
		m_studio->cut();
	} else if (a == "auto") {
		m_studio->autoTransition();
	} else if (a == "graphique" && ok && n >= 1 && n <= m_h->graphics().size()) {
		const QString mode = p.value(3);
		if (mode == "on")
			m_h->setOnAir(n - 1, true);
		else if (mode == "off")
			m_h->setOnAir(n - 1, false);
		else
			m_h->toggle(n - 1);
	} else if (a == "verset") {
		m_h->stepVerse(p.value(2) == "precedent" ? -1 : 1);
	} else if (a == "marqueur") {
		m_studio->addMarker(Marker::Highlight);
	} else if (a == "couper") { // ✂ start or end of a passage to cut
		m_studio->addMarker(Marker::Cut);
	} else if (a == "chapitre") {
		m_studio->addMarker(Marker::Chapter);
	} else if (a == "son" && m_mixer && ok && n >= 1 && n <= m_mixer->strips().size()) {
		obs_source_t *src = m_mixer->strips()[n - 1].source;
		const QString what = p.value(3);
		if (what == "volume") {
			bool good = false;
			const float db = p.value(4).toFloat(&good);
			if (good)
				AudioMixer::setVolumeDb(src, std::clamp(db, -60.0f, 10.0f));
		} else if (what == "muet") {
			const QString mode = p.value(4);
			obs_source_set_muted(src, mode == "on" ? true : mode == "off" ? false : !obs_source_muted(src));
		} else {
			*code = 404;
			return R"({"erreur":"son"})";
		}
	} else if (a == "direct") { // explicit start / stop, never a toggle (a double tap must not cut the live)
		if (p.value(2) == "demarrer" && !m_b->streaming()) {
			QString err;
			if (!m_b->startStreaming(&err)) {
				*code = 409;
				return QJsonDocument(QJsonObject{{"erreur", err}}).toJson(QJsonDocument::Compact);
			}
		} else if (p.value(2) == "arreter" && m_b->streaming()) {
			m_b->stopStreaming();
		}
	} else if (a == "ptz" && ok && n >= 1 && n <= count) {
		obs_source_t *cam = m_studio->shots()[n - 1].input;
		if (!Ptz::controllable(cam)) {
			*code = 409;
			return R"({"erreur":"ptz"})";
		}
		if (!m_ptz)
			m_ptz = new Ptz(this);
		m_ptz->setCamera(cam);
		const QString what = p.value(3);
		const float x = std::clamp(p.value(4).toFloat(), -1.0f, 1.0f), y = std::clamp(p.value(5).toFloat(), -1.0f, 1.0f);
		if (what == "bouger")
			m_ptz->move(x, y);
		else if (what == "zoom")
			m_ptz->zoom(x);
		else if (what == "position")
			m_ptz->preset(std::clamp(p.value(4).toInt(), 1, 64) - 1, p.value(5) == "memoriser");
		else if (what == "mise-au-point")
			m_ptz->autoFocus();
	} else if (a == "enregistrer") {
		if (m_b->recording())
			m_b->stopRecording();
		else
			m_b->startRecording();
	} else {
		*code = 404;
		return R"({"erreur":"action"})";
	}
	return state();
}
