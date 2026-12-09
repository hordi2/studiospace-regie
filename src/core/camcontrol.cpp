#include "camcontrol.h"
#include "ui/i18n.h"
#include "appsettings.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QTimer>
#include <cmath>
#include <algorithm>

QStringList CameraLink::brands() { return {"blackmagic", "canon", "sony", "demo"}; }

QString CameraLink::brandLabel(const QString &id)
{
	if (id == "blackmagic")
		return "Blackmagic";
	if (id == "canon")
		return "Canon";
	if (id == "sony")
		return "Sony";
	if (id == "demo")
		return T("Démonstration");
	return T("Aucune");
}

CameraLink *CameraLink::create(const QString &brand, const QString &host, QObject *parent)
{
	if (brand == "blackmagic")
		return new BlackmagicLink(host, parent);
	if (brand == "demo")
		return new DemoCameraLink(host, parent);
	if (brand == "canon" || brand == "sony")
		return new PendingCameraLink(brand, host, parent);
	return nullptr;
}

// ---------------------------------------------------------------------------
// Blackmagic REST API (/control/api/v1). Read every second; lists and the
// card every few seconds. Writes go at once and are read back.

BlackmagicLink::BlackmagicLink(const QString &host, QObject *parent)
	: CameraLink("blackmagic", host, parent), m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
	m_state.message = T("Connexion…");
	m_timer->setInterval(1000);
	connect(m_timer, &QTimer::timeout, this, &BlackmagicLink::refresh);
	m_timer->start();
	QTimer::singleShot(0, this, &BlackmagicLink::refresh);
}

QString BlackmagicLink::base() const
{
	QString h = m_host.trimmed();
	if (!h.startsWith("http://") && !h.startsWith("https://"))
		h = "http://" + h;
	while (h.endsWith('/'))
		h.chop(1);
	return h + "/control/api/v1";
}

void BlackmagicLink::get(const QString &path, std::function<void(const QJsonObject &)> done)
{
	QNetworkRequest req(QUrl(base() + path));
	req.setTransferTimeout(2500);
	QNetworkReply *r = m_net->get(req);
	connect(r, &QNetworkReply::finished, this, [this, r, path, done] {
		r->deleteLater();
		const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (r->error() != QNetworkReply::NoError && code == 0) {
			if (path == "/system/product" && ++m_failures >= 2 && m_state.online) {
				m_state.online = false;
				m_state.message = T("Caméra injoignable : vérifiez le câble réseau et l'adresse.");
				emit changed();
			} else if (path == "/system/product" && !m_state.online) {
				m_state.message = T("Caméra injoignable : vérifiez le câble réseau et l'adresse.");
				emit changed();
			}
			return;
		}
		if (code == 204 || code >= 400)
			return; // nothing there, or not on this model
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		done(o);
		emit changed();
	});
}

void BlackmagicLink::send(const QByteArray &verb, const QString &path, const QJsonObject &body)
{
	QNetworkRequest req(QUrl(base() + path));
	req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	req.setTransferTimeout(2500);
	QNetworkReply *r = m_net->sendCustomRequest(req, verb, QJsonDocument(body).toJson(QJsonDocument::Compact));
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		QTimer::singleShot(150, this, &BlackmagicLink::refresh);
	});
}

template <typename T> static QList<T> listOf(const QJsonArray &a)
{
	QList<T> out;
	for (const auto &v : a)
		out << T(v.toDouble());
	return out;
}

void BlackmagicLink::refresh()
{
	const bool slow = m_ticks++ % 5 == 0;
	get("/system/product", [this](const QJsonObject &o) {
		m_failures = 0;
		m_state.online = true;
		m_state.message.clear();
		m_state.product = o.value("productName").toString();
	});
	get("/video/iso", [this](const QJsonObject &o) { m_state.iso = o.value("iso").toInt(); });
	get("/video/gain", [this](const QJsonObject &o) { m_state.gain = o.value("gain").toInt(); });
	get("/video/whiteBalance", [this](const QJsonObject &o) { m_state.whiteBalance = o.value("whiteBalance").toInt(); });
	get("/video/whiteBalanceTint", [this](const QJsonObject &o) { m_state.tint = o.value("whiteBalanceTint").toInt(); });
	get("/video/shutter", [this](const QJsonObject &o) {
		if (o.contains("shutterAngle")) {
			m_state.shutterAngleMode = true;
			m_state.shutterAngle = o.value("shutterAngle").toDouble();
		} else if (o.contains("shutterSpeed")) {
			m_state.shutterAngleMode = false;
			m_state.shutterSpeed = o.value("shutterSpeed").toInt();
		}
	});
	get("/video/ndFilter", [this](const QJsonObject &o) { m_state.nd = o.value("stop").toDouble(); });
	get("/lens/iris", [this](const QJsonObject &o) { m_state.iris = o.value("apertureStop").toDouble(); });
	get("/lens/focus", [this](const QJsonObject &o) { m_state.focus = o.value("normalised").toDouble(); });
	get("/transports/0/record", [this](const QJsonObject &o) { m_state.recording = o.value("recording").toBool(); });
	get("/transports/0/timecode", [this](const QJsonObject &o) { m_state.timecode = o.value("display").toString(); });
	if (!slow)
		return;
	get("/video/supportedISOs", [this](const QJsonObject &o) { m_state.isos = listOf<int>(o.value("supportedISOs").toArray()); });
	get("/video/supportedGains", [this](const QJsonObject &o) { m_state.gains = listOf<int>(o.value("supportedGains").toArray()); });
	get("/video/supportedShutters", [this](const QJsonObject &o) {
		m_state.angles = listOf<double>(o.value("shutterAngles").toArray());
		m_state.speeds = listOf<int>(o.value("shutterSpeeds").toArray());
	});
	get("/video/supportedNDFilters", [this](const QJsonObject &o) { m_state.nds = listOf<double>(o.value("supportedStops").toArray()); });
	get("/video/whiteBalance/description", [this](const QJsonObject &o) {
		const QJsonObject wb = o.value("whiteBalance").toObject();
		if (wb.contains("min")) {
			m_state.wbMin = wb.value("min").toInt();
			m_state.wbMax = wb.value("max").toInt();
		}
	});
	get("/video/whiteBalanceTint/description", [this](const QJsonObject &o) {
		const QJsonObject t = o.value("whiteBalanceTint").toObject();
		if (t.contains("min")) {
			m_state.tintMin = t.value("min").toInt();
			m_state.tintMax = t.value("max").toInt();
		}
	});
	get("/lens/iris/description", [this](const QJsonObject &o) {
		m_state.irisControllable = o.value("controllable").toBool();
		const QJsonObject a = o.value("apertureStop").toObject();
		m_state.irisMin = a.value("min").toDouble();
		m_state.irisMax = a.value("max").toDouble();
	});
	get("/lens/focus/description", [this](const QJsonObject &o) { m_state.focusControllable = o.value("controllable").toBool(); });
	get("/media/active", [this](const QJsonObject &o) {
		m_state.card = o.value("deviceName").toString();
		const int index = o.value("workingsetIndex").toInt(-1);
		get("/media/workingset", [this, index](const QJsonObject &w) {
			const QJsonArray set = w.value("workingset").toArray();
			if (index >= 0 && index < set.size())
				m_state.remainingS = set[index].toObject().value("remainingRecordTime").toInt(-1);
		});
	});
	get("/camera/power", [this](const QJsonObject &o) {
		m_state.power = o.value("source").toString();
		const QJsonArray b = o.value("batteries").toArray();
		m_state.batteryPct = b.isEmpty() ? -1 : b[0].toObject().value("chargeRemainingPercent").toInt(-1);
	});
	get("/system/codecFormat", [this](const QJsonObject &o) { m_state.codec = o.value("codec").toString(); });
	get("/monitoring/display", [this](const QJsonObject &o) {
		const QJsonArray d = o.value("displays").toArray();
		if (d.isEmpty())
			return;
		const QString first = d[0].toString();
		get("/monitoring/" + first + "/displayLUT", [this](const QJsonObject &l) { m_state.lut = l.value("enabled").toBool(); });
	});
}

void BlackmagicLink::set(const QString &key, const QVariant &v)
{
	if (key == "iso")
		send("PUT", "/video/iso", {{"iso", v.toInt()}});
	else if (key == "gain")
		send("PUT", "/video/gain", {{"gain", v.toInt()}});
	else if (key == "wb")
		send("PUT", "/video/whiteBalance", {{"whiteBalance", v.toInt()}});
	else if (key == "tint")
		send("PUT", "/video/whiteBalanceTint", {{"whiteBalanceTint", v.toInt()}});
	else if (key == "shutterAngle")
		send("PUT", "/video/shutter", {{"shutterAngle", v.toDouble()}});
	else if (key == "shutterSpeed")
		send("PUT", "/video/shutter", {{"shutterSpeed", v.toInt()}});
	else if (key == "iris")
		send("PUT", "/lens/iris", {{"apertureStop", v.toDouble()}});
	else if (key == "irisStep")
		send("PUT", "/lens/iris", {{"adjustmentStep", v.toInt()}});
	else if (key == "nd")
		send("PUT", "/video/ndFilter", {{"stop", v.toDouble()}});
	else if (key == "focus")
		send("PUT", "/lens/focus", {{"normalised", v.toDouble()}});
	else if (key == "lut") {
		QPointer<BlackmagicLink> self(this);
		const bool on = v.toBool();
		get("/monitoring/display", [this, on](const QJsonObject &o) {
			for (const auto &d : o.value("displays").toArray())
				send("PUT", "/monitoring/" + d.toString() + "/displayLUT", {{"enabled", on}});
		});
	}
}

void BlackmagicLink::record(bool on)
{
	if (on)
		send("POST", "/transports/0/record", {});
	else
		send("POST", "/transports/0/stop", {});
}

void BlackmagicLink::autoFocus() { send("PUT", "/lens/focus/doAutoFocus", {{"position", QJsonObject{{"x", 0.5}, {"y", 0.5}}}}); }

void BlackmagicLink::autoWhiteBalance() { send("PUT", "/video/whiteBalance/doAuto", {}); }

// ---------------------------------------------------------------------------

DemoCameraLink::DemoCameraLink(const QString &host, QObject *parent)
	: CameraLink("demo", host, parent), m_timer(new QTimer(this))
{
	CamState &s = m_state;
	s.online = true;
	s.product = T("Caméra de démonstration");
	s.isos = {100, 200, 400, 800, 1250, 1600, 3200, 6400};
	s.iso = 800;
	s.gains = {-12, -6, 0, 6, 12, 18};
	s.angles = {45, 90, 144, 172.8, 180, 216, 270, 360};
	s.speeds = {24, 25, 30, 48, 50, 60, 100, 120, 250};
	s.shutterAngle = 180;
	s.iris = 2.8;
	s.irisMin = 1.8;
	s.irisMax = 16;
	s.irisControllable = s.focusControllable = true;
	s.nds = {0, 2, 4, 6};
	s.whiteBalance = 5600;
	s.card = "CFast 1";
	s.remainingS = 2 * 3600 + 14 * 60;
	s.batteryPct = 82;
	s.power = "Battery";
	s.codec = "BRaw:Q3";
	s.timecode = "00:00:00:00";
	m_timer->setInterval(1000);
	connect(m_timer, &QTimer::timeout, this, [this] {
		if (m_state.recording && m_state.remainingS > 0)
			--m_state.remainingS;
		emit changed();
	});
	m_timer->start();
}

void DemoCameraLink::set(const QString &key, const QVariant &v)
{
	CamState &s = m_state;
	if (key == "iso")
		s.iso = v.toInt();
	else if (key == "gain")
		s.gain = v.toInt();
	else if (key == "wb")
		s.whiteBalance = std::clamp(v.toInt(), s.wbMin, s.wbMax);
	else if (key == "tint")
		s.tint = std::clamp(v.toInt(), s.tintMin, s.tintMax);
	else if (key == "shutterAngle") {
		s.shutterAngleMode = true;
		s.shutterAngle = v.toDouble();
	} else if (key == "shutterSpeed") {
		s.shutterAngleMode = false;
		s.shutterSpeed = v.toInt();
	} else if (key == "iris")
		s.iris = std::clamp(v.toDouble(), s.irisMin, s.irisMax);
	else if (key == "irisStep") {
		static const double stops[] = {1.8, 2, 2.2, 2.5, 2.8, 3.2, 3.5, 4, 4.5, 5, 5.6, 6.3, 7.1, 8, 9, 10, 11, 13, 14, 16};
		int i = 0;
		while (i < 19 && stops[i] < s.iris - 0.01)
			++i;
		s.iris = stops[std::clamp(i + v.toInt(), 0, 19)];
	} else if (key == "nd")
		s.nd = v.toDouble();
	else if (key == "focus")
		s.focus = std::clamp(v.toDouble(), 0.0, 1.0);
	else if (key == "lut")
		s.lut = v.toBool();
	emit changed();
}

void DemoCameraLink::record(bool on)
{
	m_state.recording = on;
	emit changed();
}

void DemoCameraLink::autoFocus()
{
	m_state.focus = 0.42;
	emit changed();
}

void DemoCameraLink::autoWhiteBalance()
{
	m_state.whiteBalance = 4300;
	emit changed();
}

PendingCameraLink::PendingCameraLink(const QString &brand, const QString &host, QObject *parent)
	: CameraLink(brand, host, parent)
{
	m_state.message = brand == "canon"
				  ? T("Canon : pilotage par le protocole XC (C70, C80, C400, XF605…). Le kit de Canon est demandé, "
				      "il arrive dans une prochaine version.")
				  : T("Sony : pilotage par le Camera Remote SDK de Sony (FX3, FX30, FX6, FR7…). Le kit est en cours "
				      "d'intégration, il arrive dans une prochaine version.");
}

// ---------------------------------------------------------------------------

namespace camcontrol {

Address address(obs_source_t *source)
{
	Address a;
	if (!source)
		return a;
	obs_data_t *p = obs_source_get_private_settings(source);
	a.brand = QString::fromUtf8(obs_data_get_string(p, "cam_brand"));
	a.host = QString::fromUtf8(obs_data_get_string(p, "cam_host"));
	obs_data_release(p);
	return a;
}

void setAddress(obs_source_t *source, const Address &a)
{
	if (!source)
		return;
	obs_data_t *p = obs_source_get_private_settings(source);
	obs_data_set_string(p, "cam_brand", a.brand.toUtf8().constData());
	obs_data_set_string(p, "cam_host", a.host.toUtf8().constData());
	obs_data_release(p);
}

CameraLink *link(obs_source_t *source)
{
	static QHash<QString, QPointer<CameraLink>> links; // by source name
	if (!source)
		return nullptr;
	const QString name = QString::fromUtf8(obs_source_get_name(source));
	const Address a = address(source);
	QPointer<CameraLink> &l = links[name];
	if (l && (l->brand() != a.brand || l->host() != a.host)) {
		l->deleteLater();
		l = nullptr;
	}
	if (!l && !a.brand.isEmpty())
		l = CameraLink::create(a.brand, a.host, qApp);
	return l;
}

QString remaining(int s)
{
	if (s < 0)
		return "—";
	if (s >= 3600)
		return QString("%1 h %2").arg(s / 3600).arg((s % 3600) / 60, 2, 10, QChar('0'));
	return QString("%1 min").arg(s / 60);
}


static QList<Preset> builtIns()
{
	QList<Preset> l;
	auto add = [&](const QString &n, int iso, int wb, double angle, double nd) {
		Preset p;
		p.name = n;
		p.builtIn = true;
		p.iso = iso;
		p.whiteBalance = wb;
		p.shutterAngle = angle;
		p.nd = nd;
		l << p;
	};
	add(T("Studio, lumière LED (5600 K)"), 800, 5600, 180, 0);
	add(T("Studio, lumière chaude (3200 K)"), 800, 3200, 180, 0);
	add(T("Église, salle mixte (4300 K)"), 1250, 4300, 180, 0);
	add(T("Extérieur plein soleil"), 400, 5600, 180, 1.8);
	add(T("Concert, peu de lumière"), 3200, 4300, 180, 0);
	add(T("Anti-scintillement 50 Hz (172,8°)"), 0, 0, 172.8, -1);
	return l;
}

QList<Preset> presets()
{
	QList<Preset> l = builtIns();
	const QJsonArray arr = QJsonDocument::fromJson(appsettings::get("camera/preglages").toByteArray()).array();
	for (const QJsonValue &v : arr) {
		const QJsonObject o = v.toObject();
		Preset p;
		p.name = o.value("nom").toString();
		p.iso = o.value("iso").toInt();
		p.whiteBalance = o.value("balance").toInt();
		p.tint = o.value("teinte").toInt();
		p.angleMode = o.value("angle").toBool(true);
		p.shutterAngle = o.value("obturateurAngle").toDouble();
		p.shutterSpeed = o.value("obturateurVitesse").toInt();
		p.nd = o.value("nd").toDouble(-1);
		p.lut = o.value("lut").toInt(-1);
		if (!p.name.isEmpty())
			l << p;
	}
	return l;
}

static void storeUser(const QList<Preset> &all)
{
	QJsonArray arr;
	for (const Preset &p : all) {
		if (p.builtIn)
			continue;
		arr.append(QJsonObject{{"nom", p.name},
				       {"iso", p.iso},
				       {"balance", p.whiteBalance},
				       {"teinte", p.tint},
				       {"angle", p.angleMode},
				       {"obturateurAngle", p.shutterAngle},
				       {"obturateurVitesse", p.shutterSpeed},
				       {"nd", p.nd},
				       {"lut", p.lut}});
	}
	appsettings::set("camera/preglages", QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

void savePreset(const QString &name, const CamState &s)
{
	QList<Preset> all = presets();
	all.erase(std::remove_if(all.begin(), all.end(), [&](const Preset &p) { return !p.builtIn && p.name == name; }),
		  all.end());
	Preset p;
	p.name = name;
	p.iso = s.iso;
	p.whiteBalance = s.whiteBalance;
	p.tint = s.tint;
	p.angleMode = s.shutterAngleMode;
	p.shutterAngle = s.shutterAngleMode ? s.shutterAngle : 0;
	p.shutterSpeed = s.shutterAngleMode ? 0 : s.shutterSpeed;
	p.nd = s.nd;
	p.lut = s.lut ? 1 : 0;
	all << p;
	storeUser(all);
}

void removePreset(const QString &name)
{
	QList<Preset> all = presets();
	all.erase(std::remove_if(all.begin(), all.end(), [&](const Preset &p) { return !p.builtIn && p.name == name; }),
		  all.end());
	storeUser(all);
}

void applyPreset(CameraLink *cam, const Preset &p)
{
	if (!cam)
		return;
	const CamState &s = cam->state();
	auto nearest = [](const QList<int> &list, int v) {
		if (list.isEmpty())
			return v;
		int best = list.first();
		for (int x : list)
			if (std::abs(x - v) < std::abs(best - v))
				best = x;
		return best;
	};
	if (p.iso > 0)
		cam->set("iso", nearest(s.isos, p.iso));
	if (p.whiteBalance > 0) {
		cam->set("wb", std::clamp(p.whiteBalance, s.wbMin, s.wbMax));
		cam->set("tint", p.tint);
	}
	if (p.shutterAngle > 0)
		cam->set("shutterAngle", p.shutterAngle);
	else if (p.shutterSpeed > 0)
		cam->set("shutterSpeed", p.shutterSpeed);
	if (p.nd >= 0) {
		double nd = p.nd;
		if (!s.nds.isEmpty()) {
			nd = s.nds.first();
			for (double x : s.nds)
				if (std::abs(x - p.nd) < std::abs(nd - p.nd))
					nd = x;
		}
		cam->set("nd", nd);
	}
	if (p.lut >= 0 && bool(p.lut) != s.lut)
		cam->set("lut", bool(p.lut));
}
}
