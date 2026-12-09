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
#include <QNetworkInterface>
#include <QAuthenticator>
#include <QRegularExpression>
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
	if (brand == "canon")
		return new CanonLink(host, parent);
	if (brand == "sony")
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
// Canon XC protocol. Read every second (info.cgi answers "name==value" or
// "name:=value" lines). Values: gain in tenths of dB, shutter 1/x, iris f×100,
// ND filter 0/400/1600/6400… (stops = log2(x/100)), Kelvin with c.1.wb=kelvin.

CanonLink::CanonLink(const QString &host, QObject *parent)
	: CameraLink("canon", host, parent), m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
	QString h = host.trimmed();
	h.remove(QRegularExpression("^https?://"));
	const int at = h.lastIndexOf('@');
	if (at > 0) {
		const QString cred = h.left(at);
		m_user = cred.section(':', 0, 0);
		m_password = cred.section(':', 1);
		h = h.mid(at + 1);
	}
	while (h.endsWith('/'))
		h.chop(1);
	m_address = h;
	connect(m_net, &QNetworkAccessManager::authenticationRequired, this,
		[this](QNetworkReply *, QAuthenticator *a) {
			if (m_user.isEmpty())
				return;
			a->setUser(m_user);
			a->setPassword(m_password);
		});
	m_state.message = T("Connexion…");
	m_state.shutterAngleMode = false;
	m_state.isos.clear();
	m_state.gains = {0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36};
	m_state.nds = {0, 2, 4, 6, 8, 10};
	m_state.wbMin = 2000;
	m_state.wbMax = 15000;
	m_state.tintMin = -9;
	m_state.tintMax = 9;
	m_state.speeds = {24, 25, 30, 40, 48, 50, 60, 75, 90, 100, 120, 150, 180, 250, 500, 1000, 2000};
	m_timer->setInterval(1000);
	connect(m_timer, &QTimer::timeout, this, &CanonLink::refresh);
	m_timer->start();
	QTimer::singleShot(0, this, &CanonLink::refresh);
}

QUrl CanonLink::url(const QString &cgi, const QString &query) const
{
	QUrl u(QStringLiteral("http://%1/-wvhttp-01-/%2").arg(m_address, cgi));
	if (!query.isEmpty())
		u.setQuery(query);
	return u;
}

void CanonLink::refresh()
{
	if (m_busy)
		return;
	m_busy = true;
	QNetworkRequest req(url("info.cgi"));
	req.setTransferTimeout(2500);
	QNetworkReply *r = m_net->get(req);
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		m_busy = false;
		const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (code == 401 || r->error() == QNetworkReply::AuthenticationRequiredError) {
			m_state.online = false;
			m_state.message = m_user.isEmpty()
						  ? T("La caméra demande un identifiant : écrivez l'adresse sous la forme nom:motdepasse@adresse.")
						  : T("Identifiant ou mot de passe refusé par la caméra.");
			emit changed();
			return;
		}
		if (r->error() != QNetworkReply::NoError || code >= 400) {
			if (++m_failures >= 2 || !m_state.online) {
				m_state.online = false;
				m_state.message =
					code >= 400
						? QString(T("La caméra répond %1 : activez le contrôle à distance (XC / Navigateur à distance) dans ses réglages réseau."))
							  .arg(code)
						: T("Caméra injoignable : vérifiez le câble réseau et l'adresse.");
				emit changed();
			}
			return;
		}
		m_failures = 0;
		parse(r->readAll());
		m_state.online = true;
		m_state.message.clear();
		emit changed();
	});
}

static int ndStops(int raw) { return raw <= 0 ? 0 : int(std::lround(std::log2(raw / 100.0))); }
static int ndRaw(double stops) { return stops <= 0 ? 0 : int(std::lround(100 * std::pow(2.0, stops))); }

void CanonLink::parse(const QByteArray &body)
{
	CamState &s = m_state;
	auto ints = [](const QString &v) {
		QList<int> l;
		for (const QString &x : v.split(',', Qt::SkipEmptyParts)) {
			bool ok = false;
			const int n = x.trimmed().toInt(&ok);
			if (ok)
				l << n;
		}
		return l;
	};
	for (const QByteArray &rawLine : body.split('\n')) {
		const QString line = QString::fromUtf8(rawLine).trimmed();
		const int eq = line.indexOf('=');
		if (eq <= 0)
			continue;
		QString name = line.left(eq), value = line.mid(eq + 1);
		if (name.endsWith(':'))
			name.chop(1);
		else if (value.startsWith('='))
			value.remove(0, 1);
		if (name == "c.1.type") {
			s.product = "Canon " + value;
		} else if (name == "c.1.me.gain") {
			s.gain = int(std::lround(value.toDouble() / 10.0));
		} else if (name == "c.1.me.gain.list") {
			QList<int> g;
			for (int x : ints(value))
				if (x % 10 == 0 && !g.contains(x / 10))
					g << x / 10;
			if (g.size() > 1)
				s.gains = g;
		} else if (name == "c.1.me.shutter") {
			if (value.toInt() > 0)
				s.shutterSpeed = value.toInt();
		} else if (name == "c.1.me.shutter.list") {
			const QList<int> l = ints(value);
			if (l.size() > 1)
				s.speeds = l;
		} else if (name == "c.1.me.diaphragm") {
			s.iris = value.toInt() / 100.0;
		} else if (name == "c.1.me.diaphragm.list") {
			m_irisList = ints(value);
			std::sort(m_irisList.begin(), m_irisList.end());
			if (!m_irisList.isEmpty()) {
				s.irisMin = m_irisList.first() / 100.0;
				s.irisMax = m_irisList.last() / 100.0;
			}
		} else if (name == "c.1.me.diaphragm.mode") {
			s.irisControllable = true; // manual or auto: a write switches it to manual
		} else if (name == "c.1.nd.filter") {
			s.nd = ndStops(value.toInt());
		} else if (name == "c.1.nd.filter.list") {
			QList<double> l;
			for (int x : ints(value))
				l << ndStops(x);
			if (l.size() > 1)
				s.nds = l;
		} else if (name == "c.1.wb.kelvin") {
			if (value.toInt() > 0)
				s.whiteBalance = value.toInt();
		} else if (name == "c.1.wb.kelvin.list") {
			m_kelvins = ints(value);
			if (!m_kelvins.isEmpty()) {
				s.wbMin = *std::min_element(m_kelvins.begin(), m_kelvins.end());
				s.wbMax = *std::max_element(m_kelvins.begin(), m_kelvins.end());
			}
		} else if (name == "c.1.wb.shift.rgain") {
			s.tint = value.toInt(); // shown as the red/blue shift
		} else if (name == "c.1.focus") {
			s.focusControllable = true;
		} else if (name == "f.rec.status") {
			s.recording = value == "rec" || value == "recording";
		} else if (name == "f.rec.media1.status") {
			s.card = value == "none" ? QString() : value == "recordable" || value == "rec" ? T("Carte A") : T("Carte A pleine");
		} else if (name == "f.rec.media1.remainingtime") {
			s.remainingS = value.toInt() >= 0 ? value.toInt() * 60 : -1;
		} else if (name == "f.rec.format.media1") {
			s.codec = value;
		} else if (name == "f.rec.timecode" || name == "f.timecode") {
			s.timecode = value;
		} else if (name == "f.battery.remaining" || name == "f.battery") {
			bool ok = false;
			const int pct = value.toInt(&ok);
			if (ok)
				s.batteryPct = pct;
		}
	}
}

void CanonLink::control(const QString &query)
{
	QNetworkRequest req(url("control.cgi", query));
	req.setTransferTimeout(2500);
	QNetworkReply *r = m_net->get(req);
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		QTimer::singleShot(150, this, &CanonLink::refresh);
	});
}

void CanonLink::set(const QString &key, const QVariant &v)
{
	CamState &s = m_state;
	if (key == "gain") {
		s.gain = v.toInt();
		control(QStringLiteral("c.1.me.gain.mode=manual&c.1.me.gain=%1").arg(v.toInt() * 10));
	} else if (key == "iso") {
		// Canon XC speaks gain: ISO 800 is 0 dB on the cinema bodies, +6 dB per doubling.
		const int db = int(std::lround(6.0 * std::log2(std::max(1, v.toInt()) / 800.0)));
		set("gain", std::clamp(db, -6, 54));
		return;
	} else if (key == "shutterSpeed") {
		s.shutterSpeed = v.toInt();
		control(QStringLiteral("c.1.me.shutter.mode=speed&c.1.me.shutter=%1").arg(v.toInt()));
	} else if (key == "shutterAngle") {
		// Angle → speed at 25 i/s (172.8° = 1/52, the camera keeps its nearest step).
		int speed = int(std::lround(25.0 * 360.0 / std::max(1.0, v.toDouble())));
		if (!s.speeds.isEmpty()) {
			int best = s.speeds.first();
			for (int x : s.speeds)
				if (std::abs(x - speed) < std::abs(best - speed))
					best = x;
			speed = best;
		}
		set("shutterSpeed", speed);
		return;
	} else if (key == "iris" || key == "irisStep") {
		QList<int> list = m_irisList;
		if (list.isEmpty())
			list = {180, 200, 220, 240, 260, 280, 310, 340, 370, 400, 440, 480, 520, 560, 620, 670, 730, 800,
				870, 950, 1000, 1100, 1200, 1400, 1600, 1900, 2200};
		int target;
		if (key == "iris") {
			target = int(std::lround(v.toDouble() * 100));
		} else {
			const int now = int(std::lround(s.iris * 100));
			int i = 0;
			while (i < list.size() - 1 && list[i] < now)
				++i;
			i = std::clamp(i + (v.toInt() > 0 ? 1 : -1), 0, int(list.size()) - 1);
			target = list[i];
		}
		s.iris = target / 100.0;
		control(QStringLiteral("c.1.me.diaphragm.mode=manual&c.1.me.diaphragm=%1").arg(target));
	} else if (key == "nd") {
		s.nd = v.toDouble();
		control(QStringLiteral("c.1.nd.filter=%1").arg(ndRaw(v.toDouble())));
	} else if (key == "wb") {
		int k = v.toInt();
		if (!m_kelvins.isEmpty()) { // the camera only takes its own steps
			int best = m_kelvins.first();
			for (int x : m_kelvins)
				if (std::abs(x - k) < std::abs(best - k))
					best = x;
			k = best;
		}
		s.whiteBalance = k;
		control(QStringLiteral("c.1.wb=kelvin&c.1.wb.kelvin=%1").arg(k));
	} else if (key == "tint") {
		s.tint = v.toInt();
		control(QStringLiteral("c.1.wb.shift.rgain=%1&c.1.wb.shift.bgain=%2").arg(v.toInt()).arg(-v.toInt()));
	} else if (key == "focus") {
		control(QStringLiteral("focus=manual&c.1.focus.value=%1").arg(int(std::lround(v.toDouble() * 1000))));
	} else if (key == "lut") {
		s.lut = v.toBool(); // the monitor LUT is not in XC: kept for the régie's own display
	}
	emit changed();
}

void CanonLink::record(bool on)
{
	m_state.recording = on;
	control(QStringLiteral("f.rec=%1").arg(on ? "on" : "off"));
	emit changed();
}

void CanonLink::autoFocus() { control("c.1.focus.action=one_shot"); }

void CanonLink::autoWhiteBalance() { control("c.1.wb=auto"); }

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

// ---------------------------------------------------------------------------
// Network search. 48 probes at a time, 900 ms each: a /24 takes about 5 s.

CineFinder::CineFinder(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

int CineFinder::progress() const
{
	return m_total == 0 ? 100 : 100 * (m_total - int(m_queue.size()) - m_pending) / m_total;
}

void CineFinder::search()
{
	m_found.clear();
	m_queue.clear();
	if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERAS_TEST")) {
		m_queue = qEnvironmentVariable("STUDIOSPACE_CAMERAS_TEST").split(',', Qt::SkipEmptyParts);
	} else {
		for (const QNetworkInterface &nif : QNetworkInterface::allInterfaces()) {
			if (!(nif.flags() & QNetworkInterface::IsUp) || (nif.flags() & QNetworkInterface::IsLoopBack))
				continue;
			for (const QNetworkAddressEntry &e : nif.addressEntries()) {
				const QHostAddress ip = e.ip();
				if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLinkLocal())
					continue;
				const quint32 base = ip.toIPv4Address() & 0xFFFFFF00u;
				for (quint32 i = 1; i < 255; ++i) {
					const quint32 a = base | i;
					if (a != ip.toIPv4Address())
						m_queue << QHostAddress(a).toString();
				}
			}
		}
		m_queue.removeDuplicates();
	}
	m_total = m_queue.size();
	m_pending = 0;
	if (m_queue.isEmpty()) {
		emit finished();
		return;
	}
	for (int i = 0; i < 48; ++i)
		next();
}

void CineFinder::next()
{
	if (m_queue.isEmpty()) {
		if (m_pending == 0)
			emit finished();
		return;
	}
	probe(m_queue.takeFirst());
}

void CineFinder::probe(const QString &host)
{
	auto ask = [this, host](const QString &path, std::function<void(int, const QByteArray &)> done) {
		++m_pending;
		QNetworkRequest req(QUrl("http://" + host + path));
		req.setTransferTimeout(900);
		QNetworkReply *r = m_net->get(req);
		connect(r, &QNetworkReply::finished, this, [this, r, done] {
			r->deleteLater();
			--m_pending;
			done(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
			next();
		});
	};
	auto add = [this](const FoundCine &c) {
		for (const auto &f : m_found)
			if (f.host == c.host)
				return;
		m_found << c;
		emit foundOne(c);
	};
	// One probe per address keeps the scan short; the second only when the first answered something.
	ask("/control/api/v1/system/product", [this, host, add, ask](int code, const QByteArray &body) {
		if (code == 200) {
			const QJsonObject o = QJsonDocument::fromJson(body).object();
			if (o.contains("productName")) {
				add({"blackmagic", host, o.value("productName").toString()});
				return;
			}
		}
		if (code == 0)
			return; // nothing at this address
		ask("/-wvhttp-01-/info.cgi", [host, add](int c2, const QByteArray &b2) {
			if (c2 == 401) {
				add({"canon", host, T("Canon (mot de passe demandé)")});
			} else if (c2 == 200) {
				QString model = T("Canon");
				for (const QByteArray &l : b2.split('\n'))
					if (l.startsWith("c.1.type"))
						model = "Canon " + QString::fromUtf8(l.mid(l.lastIndexOf('=') + 1)).trimmed();
				add({"canon", host, model});
			}
		});
	});
}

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
