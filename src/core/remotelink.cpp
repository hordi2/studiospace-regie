#include "remotelink.h"
#include "appsettings.h"
#include "guests.h"
#include "remote.h"
#include <obs.h>
#include <rtc/rtc.hpp>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cstring>

struct RemoteLink::Phone {
	std::shared_ptr<rtc::PeerConnection> pc;
	std::shared_ptr<rtc::DataChannel> dc;
	qint64 born = 0;
	bool open = false;
	~Phone()
	{
		try {
			if (dc)
				dc->close();
			if (pc)
				pc->close();
		} catch (...) {
		}
	}
};

namespace {
constexpr int kMaxPhones = 6;

QString makeRoom()
{
	QByteArray b(16, 0);
	for (char &c : b)
		c = char(QRandomGenerator::system()->bounded(256));
	return "tc-" + QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::vector<rtc::IceServer> iceFrom(const QJsonObject &ice)
{
	std::vector<rtc::IceServer> out;
	for (const QJsonValue &v : ice.value("iceServers").toArray()) {
		const QJsonObject o = v.toObject();
		const QJsonArray urls = o.value("urls").isString() ? QJsonArray{o.value("urls")} : o.value("urls").toArray();
		for (const QJsonValue &u : urls) {
			const QString url = u.toString();
			if (!(url.startsWith("stun:") || url.startsWith("turn:") || url.startsWith("turns:")))
				continue;
			try {
				rtc::IceServer s(url.toStdString());
				if (s.type == rtc::IceServer::Type::Turn) {
					s.username = o.value("username").toString().toStdString();
					s.password = o.value("credential").toString().toStdString();
				}
				out.push_back(s);
			} catch (...) {
			}
		}
	}
	if (out.empty())
		out.emplace_back(std::string("stun:stun.l.google.com:19302"));
	return out;
}
} // namespace

RemoteLink::RemoteLink(Remote *remote, QObject *parent)
	: QObject(parent), m_remote(remote), m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
	m_room = appsettings::get("telecommande/salle").toString();
	if (!m_room.startsWith("tc-"))
		newRoom();
	connect(m_timer, &QTimer::timeout, this, &RemoteLink::poll);
	// On by default (Hordi, 2026-12-28): the QR code works from another Wi-Fi or 4G
	// without touching anything. The relay is only asked while the télécommande is on.
	if (appsettings::get("telecommande/internet", true).toBool())
		setEnabled(true);
}

RemoteLink::~RemoteLink()
{
	m_phones.clear();
}

QString RemoteLink::defaultPage()
{
	return "https://studiospace.me/telecommande/";
}

QString RemoteLink::relay() const
{
	// The guests' relay when it is on the internet; a relay on this computer
	// (guests on the same Wi-Fi) cannot be reached from a phone on 4G.
	QString r = appsettings::get("telecommande/relais").toString(); // tests, or a relay of our own
	if (r.isEmpty() && GuestHub::instance())
		r = GuestHub::instance()->relayUrl();
	if (!appsettings::get("telecommande/relais").toString().isEmpty())
		return r;
	if (r.isEmpty() || r.contains("127.0.0.1") || r.contains("localhost"))
		r = GuestHub::defaultRelay();
	while (r.endsWith('/'))
		r.chop(1);
	return r;
}

QString RemoteLink::link(const QString &pin) const
{
	QString page = appsettings::get("telecommande/page", defaultPage()).toString();
	const QString r = relay();
	if (r != GuestHub::defaultRelay())
		page += "?relais=" + QString::fromUtf8(QUrl::toPercentEncoding(r));
	return page + "#" + m_room + "." + pin;
}

void RemoteLink::newRoom()
{
	m_room = makeRoom();
	appsettings::set("telecommande/salle", m_room);
	m_phones.clear();
	m_lastSeq = 0;
	m_caughtUp = false;
	emit changed();
}

void RemoteLink::setEnabled(bool on)
{
	m_on = on;
	appsettings::set("telecommande/internet", on);
	if (on) {
		m_caughtUp = false;
		m_timer->start(1200);
		poll();
	} else {
		m_timer->stop();
		m_phones.clear();
	}
	emit changed();
}

int RemoteLink::phones() const
{
	int n = 0;
	for (const auto &p : m_phones)
		n += p->open;
	return n;
}

void RemoteLink::fetchIce()
{
	m_iceAt = QDateTime::currentMSecsSinceEpoch();
	QNetworkReply *r = m_net->get(QNetworkRequest(QUrl(relay() + "/rtc/ice")));
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		if (o.contains("iceServers"))
			m_ice = o;
		else
			m_iceAt = QDateTime::currentMSecsSinceEpoch() - 9 * 60 * 1000; // retry in a minute
	});
}

void RemoteLink::poll()
{
	if (!m_on || m_polling || !m_remote->enabled())
		return;
	if (QDateTime::currentMSecsSinceEpoch() - m_iceAt > 10 * 60 * 1000)
		fetchIce();
	m_polling = true;
	QNetworkRequest req(QUrl(QString("%1/rtc/%2/regie?after=%3").arg(relay(), m_room).arg(m_lastSeq)));
	req.setTransferTimeout(8000);
	QNetworkReply *r = m_net->get(req);
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		m_polling = false;
		if (r->error() != QNetworkReply::NoError)
			return;
		const QJsonArray arr = QJsonDocument::fromJson(r->readAll()).array();
		const bool fresh = m_caughtUp;
		m_caughtUp = true;
		for (const QJsonValue &v : arr) {
			const QJsonObject o = v.toObject();
			const qint64 seq = qint64(o.value("seq").toDouble());
			if (seq <= m_lastSeq)
				continue;
			m_lastSeq = seq;
			// Messages from before the régie started are stale: a phone
			// waiting for the régie says hello again every few seconds.
			if (fresh)
				handle(o.value("msg").toObject());
		}
	});
}

void RemoteLink::post(const QJsonObject &msg)
{
	QNetworkRequest req(QUrl(QString("%1/rtc/%2/invite").arg(relay(), m_room)));
	req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	QNetworkReply *r = m_net->post(req, QJsonDocument(msg).toJson(QJsonDocument::Compact));
	connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
}

void RemoteLink::handle(const QJsonObject &msg)
{
	const QString type = msg.value("type").toString();
	const QString sid = msg.value("sid").toString().left(64);
	if (sid.isEmpty())
		return;
	if (type == "hello") {
		if (auto it = m_phones.find(sid); it != m_phones.end() && (*it)->pc &&
						     (*it)->pc->state() != rtc::PeerConnection::State::Failed &&
						     (*it)->pc->state() != rtc::PeerConnection::State::Closed)
			return; // already calling this page
		// Room for the newcomer: the oldest phone goes.
		while (m_phones.size() >= kMaxPhones) {
			auto oldest = m_phones.begin();
			for (auto it = m_phones.begin(); it != m_phones.end(); ++it)
				if ((*it)->born < (*oldest)->born)
					oldest = it;
			m_phones.erase(oldest);
		}
		auto phone = std::make_shared<Phone>();
		phone->born = QDateTime::currentMSecsSinceEpoch();
		rtc::Configuration cfg;
		cfg.iceServers = iceFrom(m_ice);
		cfg.maxMessageSize = 1024 * 1024;
		try {
			phone->pc = std::make_shared<rtc::PeerConnection>(cfg);
		} catch (const std::exception &e) {
			blog(LOG_WARNING, "[télécommande 4G] %s", e.what());
			return;
		}
		QPointer<RemoteLink> self(this);
		std::weak_ptr<Phone> weak = phone;
		phone->pc->onGatheringStateChange([self, sid, weak](rtc::PeerConnection::GatheringState s) {
			if (s != rtc::PeerConnection::GatheringState::Complete)
				return;
			auto p = weak.lock();
			if (!p)
				return;
			auto d = p->pc->localDescription();
			if (!d)
				return;
			const QString sdp = QString::fromStdString(std::string(*d));
			QMetaObject::invokeMethod(
				self.data(),
				[self, sid, sdp] {
					if (self)
						self->post(QJsonObject{{"type", "offer"}, {"sdp", sdp}, {"sid", sid}});
				},
				Qt::QueuedConnection);
		});
		phone->pc->onStateChange([self, sid](rtc::PeerConnection::State st) {
			if (st != rtc::PeerConnection::State::Failed && st != rtc::PeerConnection::State::Closed &&
			    st != rtc::PeerConnection::State::Disconnected)
				return;
			QMetaObject::invokeMethod(
				self.data(),
				[self, sid] {
					if (!self)
						return;
					// A phone that comes back says hello again and gets a new call.
					if (auto it = self->m_phones.find(sid); it != self->m_phones.end()) {
						const bool was = (*it)->open;
						std::shared_ptr<Phone> gone = *it;
						self->m_phones.erase(it);
						QTimer::singleShot(0, self.data(), [gone] {}); // closed outside its own callback
						if (was)
							emit self->changed();
					}
				},
				Qt::QueuedConnection);
		});
		rtc::DataChannelInit init; // reliable and ordered
		phone->dc = phone->pc->createDataChannel("regie", init);
		phone->dc->onOpen([self, sid] {
			QMetaObject::invokeMethod(
				self.data(),
				[self, sid] {
					if (!self)
						return;
					if (auto it = self->m_phones.find(sid); it != self->m_phones.end()) {
						(*it)->open = true;
						blog(LOG_INFO, "[télécommande 4G] téléphone connecté");
						emit self->changed();
					}
				},
				Qt::QueuedConnection);
		});
		phone->dc->onMessage([](rtc::binary) {},
				     [self, sid](rtc::string s) {
					     const QByteArray text = QByteArray::fromStdString(s);
					     QMetaObject::invokeMethod(
						     self.data(),
						     [self, sid, text] {
							     if (self)
								     self->request(sid, text);
						     },
						     Qt::QueuedConnection);
				     });
		m_phones.insert(sid, phone);
		phone->pc->setLocalDescription(); // offer; sent once the candidates are gathered
	} else if (type == "answer") {
		auto it = m_phones.find(sid);
		if (it == m_phones.end())
			return;
		try {
			(*it)->pc->setRemoteDescription(rtc::Description(msg.value("sdp").toString().toStdString(), "answer"));
		} catch (const std::exception &e) {
			blog(LOG_WARNING, "[télécommande 4G] réponse refusée : %s", e.what());
		}
	} else if (type == "bye") {
		if (m_phones.remove(sid))
			emit changed();
	}
}

void RemoteLink::request(const QString &sid, const QByteArray &text)
{
	auto it = m_phones.find(sid);
	if (it == m_phones.end() || !(*it)->dc)
		return;
	std::shared_ptr<rtc::DataChannel> dc = (*it)->dc;
	const QJsonObject q = QJsonDocument::fromJson(text).object();
	const double id = q.value("i").toDouble();
	const QString method = q.value("m").toString("GET");
	const QUrl url(q.value("p").toString());
	const QString pin = q.value("pin").toString();
	const QString path = url.path();
	int code = 200;
	try {
		if (path.startsWith("/api/image/") && pin == m_remote->pin()) {
			const QString which = path.section('/', 3, 3);
			const QByteArray jpg =
				m_remote->picture(which == "programme" ? 0 : which.toInt(), QUrlQuery(url).queryItemValue("l").toInt());
			if (!jpg.isEmpty()) {
				rtc::binary b(4 + size_t(jpg.size()));
				const quint32 n = quint32(id);
				for (int k = 0; k < 4; ++k)
					b[size_t(k)] = std::byte((n >> (8 * k)) & 0xff);
				std::memcpy(b.data() + 4, jpg.constData(), size_t(jpg.size()));
				dc->send(std::move(b));
				return;
			}
			code = 404;
			dc->send(QJsonDocument(QJsonObject{{"i", id}, {"c", code}, {"b", R"({"erreur":"image"})"}})
					 .toJson(QJsonDocument::Compact)
					 .toStdString());
			return;
		}
		const QByteArray body = m_remote->handle(method, path, pin, &code);
		dc->send(QJsonDocument(QJsonObject{{"i", id}, {"c", code}, {"b", QString::fromUtf8(body)}})
				 .toJson(QJsonDocument::Compact)
				 .toStdString());
	} catch (const std::exception &e) {
		blog(LOG_WARNING, "[télécommande 4G] envoi : %s", e.what());
	}
}
