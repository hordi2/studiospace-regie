#include <algorithm>
#include "guests.h"
#include "appsettings.h"
#include "guestpeer.h"
#include "ui/i18n.h"
#include <rtc/rtc.hpp>
#include <QDateTime>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

static GuestHub *g_hub = nullptr;

// --- Sources ---------------------------------------------------------------

namespace guests {

QString newRoom()
{
	QByteArray b(16, 0);
	for (char &c : b)
		c = char(QRandomGenerator::system()->bounded(256));
	return QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

struct GuestSource {
	obs_source_t *source;
	QString room;
	bool audio;
};

static QString roomOf(obs_data_t *settings)
{
	QString room = QString::fromUtf8(obs_data_get_string(settings, "room"));
	if (room.isEmpty()) {
		room = newRoom();
		obs_data_set_string(settings, "room", room.toUtf8().constData());
	}
	return room;
}

static void *create(obs_data_t *settings, obs_source_t *source, bool audio)
{
	auto *g = new GuestSource{source, roomOf(settings), audio};
	if (!audio)
		obs_source_set_async_unbuffered(source, true);
	if (GuestHub *h = GuestHub::instance())
		audio ? h->attachAudio(g->room, source) : h->attachVideo(g->room, source);
	return g;
}

static void destroy(void *data)
{
	auto *g = static_cast<GuestSource *>(data);
	if (GuestHub *h = GuestHub::instance())
		g->audio ? h->detachAudio(g->room, g->source) : h->detachVideo(g->room, g->source);
	delete g;
}

void registerSources()
{
	obs_source_info v = {};
	v.id = kVideoId;
	v.type = OBS_SOURCE_TYPE_INPUT;
	v.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_DO_NOT_DUPLICATE;
	v.get_name = [](void *) { return "Invité à distance"; };
	v.create = [](obs_data_t *s, obs_source_t *src) { return create(s, src, false); };
	v.destroy = destroy;
	v.icon_type = OBS_ICON_TYPE_CAMERA;
	obs_register_source(&v);

	obs_source_info a = {};
	a.id = kAudioId;
	a.type = OBS_SOURCE_TYPE_INPUT;
	a.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	a.get_name = [](void *) { return "Voix d'un invité"; };
	a.create = [](obs_data_t *s, obs_source_t *src) { return create(s, src, true); };
	a.destroy = destroy;
	a.icon_type = OBS_ICON_TYPE_AUDIO_INPUT;
	obs_register_source(&a);
}

} // namespace guests

// --- Built-in relay ("Cet ordinateur") ---------------------------------------
//
// Same protocol as the online relay:
//   GET  /invite/                     the guest page
//   GET  /rtc/ice                     ICE servers for both sides
//   POST /rtc/<link>/<box>            leave a message in <box> ("regie" or "invite")
//   GET  /rtc/<link>/<box>?after=N    messages of <box> newer than N

namespace {
class LocalRelay : public QTcpServer {
public:
	using QTcpServer::QTcpServer;

protected:
	void incomingConnection(qintptr fd) override
	{
		auto *s = new QTcpSocket(this);
		s->setSocketDescriptor(fd);
		auto *buf = new QByteArray;
		connect(s, &QTcpSocket::disconnected, s, [s, buf] {
			delete buf;
			s->deleteLater();
		});
		connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
			buf->append(s->readAll());
			const int end = buf->indexOf("\r\n\r\n");
			if (end < 0)
				return;
			const QList<QByteArray> lines = buf->left(end).split('\n');
			const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
			int length = 0;
			for (const QByteArray &l : lines)
				if (l.toLower().startsWith("content-length:"))
					length = l.mid(15).trimmed().toInt();
			if (buf->size() < end + 4 + length)
				return;
			const QByteArray body = buf->mid(end + 4, length);
			buf->clear();
			answer(s, QString::fromLatin1(first.value(0)), QUrl(QString::fromLatin1(first.value(1))), body);
		});
	}

private:
	void reply(QTcpSocket *s, int code, const QByteArray &type, const QByteArray &body)
	{
		QByteArray h = "HTTP/1.1 " + QByteArray::number(code) + (code < 300 ? " OK" : " Error") + "\r\n";
		h += "Content-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
		h += "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: content-type\r\n";
		h += "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\nCache-Control: no-store\r\n";
		h += "Connection: close\r\n\r\n";
		s->write(h + body);
		s->disconnectFromHost();
	}

	void answer(QTcpSocket *s, const QString &method, const QUrl &url, const QByteArray &body)
	{
		const QString path = url.path();
		if (method == "OPTIONS")
			return reply(s, 204, "text/plain", {});
		if (method == "GET" && (path == "/invite" || path == "/invite/" || path == "/")) {
			QFile f(":/invite/index.html");
			f.open(QIODevice::ReadOnly);
			return reply(s, 200, "text/html; charset=utf-8", f.readAll());
		}
		if (method == "GET" && path == "/rtc/ice")
			return reply(s, 200, "application/json",
				     R"({"iceServers":[{"urls":["stun:stun.l.google.com:19302"]}]})");
		const QStringList parts = path.split('/', Qt::SkipEmptyParts);
		if (parts.size() == 3 && parts[0] == "rtc" && (parts[2] == "regie" || parts[2] == "invite")) {
			const QString box = parts[1] + "/" + parts[2];
			if (method == "POST") {
				const QJsonObject msg = QJsonDocument::fromJson(body).object();
				if (msg.isEmpty() || body.size() > 64 * 1024)
					return reply(s, 400, "application/json", R"({"error":"message"})");
				m_boxes[box].push_back({++m_seq, msg});
				return reply(s, 200, "application/json", QByteArray("{\"seq\":") + QByteArray::number(m_seq) + "}");
			}
			const qint64 after = QUrlQuery(url).queryItemValue("after").toLongLong();
			QJsonArray out;
			for (const auto &m : m_boxes.value(box))
				if (m.first > after)
					out.append(QJsonObject{{"seq", double(m.first)}, {"msg", m.second}});
			return reply(s, 200, "application/json", QJsonDocument(out).toJson(QJsonDocument::Compact));
		}
		reply(s, 404, "text/plain", "introuvable");
	}

	QHash<QString, QVector<QPair<qint64, QJsonObject>>> m_boxes;
	qint64 m_seq = 0;
};

QString lanAddress()
{
	for (const QHostAddress &a : QNetworkInterface::allAddresses())
		if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback())
			return a.toString();
	return "127.0.0.1";
}
} // namespace

// --- Hub -------------------------------------------------------------------

GuestHub::GuestHub(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
	g_hub = this;
	m_relay = appsettings::get("invites/relais", defaultRelay()).toString();
	m_page = appsettings::get("invites/page", defaultPage()).toString();
	if (appsettings::get("invites/local", false).toBool())
		useLocalRelay();
	connect(m_timer, &QTimer::timeout, this, &GuestHub::poll);
	m_timer->start(1000);
	audio_convert_info conv = {};
	conv.samples_per_sec = 48000;
	conv.format = AUDIO_FORMAT_FLOAT_PLANAR;
	conv.speakers = SPEAKERS_STEREO;
	obs_add_raw_audio_callback(guests::kReturnMix, &conv, &GuestHub::onReturnAudio, this);
}

GuestHub::~GuestHub()
{
	obs_remove_raw_audio_callback(guests::kReturnMix, &GuestHub::onReturnAudio, this);
	QHash<QString, Guest> all;
	{
		std::lock_guard<std::mutex> g(m_lock);
		all.swap(m_guests);
	}
	all.clear(); // closes the calls
	g_hub = nullptr;
}

GuestHub *GuestHub::instance()
{
	return g_hub;
}

QString GuestHub::defaultRelay()
{
	return "https://br-spring-leaf-b56qqvmo-rtc.compute.c-7.us-east-2.aws.neon.tech";
}

QString GuestHub::defaultPage()
{
	return "https://studiospace.me/invite/";
}

void GuestHub::setRelay(const QString &relay, const QString &page)
{
	m_relay = relay.trimmed().isEmpty() ? defaultRelay() : relay.trimmed();
	m_page = page.trimmed().isEmpty() ? defaultPage() : page.trimmed();
	while (m_relay.endsWith('/'))
		m_relay.chop(1);
	if (m_server) {
		m_server->close();
		m_server->deleteLater();
		m_server = nullptr;
	}
	m_localRelay = false;
	appsettings::set("invites/relais", m_relay);
	appsettings::set("invites/page", m_page);
	appsettings::set("invites/local", false);
	m_iceFetchedMs = 0;
	emit changed();
}

bool GuestHub::useLocalRelay(int port)
{
	if (!m_server) {
		m_server = new LocalRelay(this);
		if (!m_server->listen(QHostAddress::Any, quint16(port))) {
			blog(LOG_WARNING, "[invités] port %d occupé", port);
			delete m_server;
			m_server = nullptr;
			return false;
		}
	}
	m_localRelay = true;
	m_relay = QString("http://127.0.0.1:%1").arg(port);
	m_page = QString("http://%1:%2/invite/").arg(lanAddress()).arg(port);
	appsettings::set("invites/local", true);
	m_iceFetchedMs = 0;
	emit changed();
	return true;
}

QString GuestHub::linkFor(const QString &room, bool camera) const
{
	return linkForMode(room, camera ? QStringLiteral("camera") : QString());
}

QString GuestHub::linkForMode(const QString &room, const QString &mode) const
{
	QUrlQuery q;
	if (!mode.isEmpty())
		q.addQueryItem("mode", mode);
	if (!m_localRelay && m_relay != defaultRelay())
		q.addQueryItem("relais", QString::fromUtf8(QUrl::toPercentEncoding(m_relay)));
	QString link = m_page;
	if (!q.isEmpty())
		link += "?" + q.toString(QUrl::FullyEncoded);
	return link + "#" + room;
}

QString GuestHub::linkFor(const QString &room) const
{
	bool camera = false;
	{
		std::lock_guard<std::mutex> g(m_lock);
		camera = m_guests.value(room).camera;
	}
	return linkFor(room, camera);
}

obs_source_t *GuestHub::videoSource(const QString &room) const
{
	std::lock_guard<std::mutex> g(m_lock);
	auto it = m_guests.find(room);
	return it != m_guests.end() && it->sink ? it->sink->getVideo() : nullptr;
}

QString GuestHub::stateLabel(State s)
{
	switch (s) {
	case Waiting:
		return T("En attente");
	case Calling:
		return T("Connexion…");
	case Connected:
		return T("Connecté");
	case Lost:
		return T("Coupé");
	}
	return {};
}

QVector<GuestHub::Info> GuestHub::guests() const
{
	std::lock_guard<std::mutex> g(m_lock);
	QVector<Info> out;
	for (auto it = m_guests.begin(); it != m_guests.end(); ++it) {
		const Guest &gs = it.value();
		if (!gs.video && !gs.audio)
			continue;
		Info i;
		i.room = it.key();
		i.name = QString::fromUtf8(obs_source_get_name(gs.video ? gs.video : gs.audio));
		i.guestName = gs.guestName;
		i.state = gs.state;
		i.hasAudio = gs.audio;
		i.camera = gs.camera;
		if (gs.peer) {
			i.width = gs.peer->videoWidth();
			i.height = gs.peer->videoHeight();
		}
		i.capWidth = gs.capWidth;
		i.capHeight = gs.capHeight;
		i.capFps = gs.capFps;
		i.fps = gs.fps;
		out << i;
	}
	std::sort(out.begin(), out.end(), [](const Info &a, const Info &b) { return a.name < b.name; });
	return out;
}

void GuestHub::attachVideo(const QString &room, obs_source_t *src)
{
	{
		std::lock_guard<std::mutex> g(m_lock);
		Guest &gs = m_guests[room];
		if (!gs.sink)
			gs.sink = std::make_shared<GuestSink>();
		gs.video = src;
		obs_data_t *st = obs_source_get_settings(src);
		gs.camera = QString::fromUtf8(obs_data_get_string(st, "mode")) == "camera";
		obs_data_release(st);
		gs.sink->setVideo(src);
	}
	QMetaObject::invokeMethod(this, &GuestHub::changed, Qt::QueuedConnection);
}

void GuestHub::detachVideo(const QString &room, obs_source_t *src)
{
	{
		std::lock_guard<std::mutex> g(m_lock);
		auto it = m_guests.find(room);
		if (it == m_guests.end() || it->video != src)
			return;
		it->video = nullptr;
		it->sink->setVideo(nullptr);
	}
	QMetaObject::invokeMethod(this, &GuestHub::changed, Qt::QueuedConnection);
}

void GuestHub::attachAudio(const QString &room, obs_source_t *src)
{
	{
		std::lock_guard<std::mutex> g(m_lock);
		Guest &gs = m_guests[room];
		if (!gs.sink)
			gs.sink = std::make_shared<GuestSink>();
		gs.audio = src;
		gs.sink->setAudio(src);
	}
	QMetaObject::invokeMethod(this, &GuestHub::changed, Qt::QueuedConnection);
}

void GuestHub::detachAudio(const QString &room, obs_source_t *src)
{
	{
		std::lock_guard<std::mutex> g(m_lock);
		auto it = m_guests.find(room);
		if (it == m_guests.end() || it->audio != src)
			return;
		it->audio = nullptr;
		it->sink->setAudio(nullptr);
	}
	QMetaObject::invokeMethod(this, &GuestHub::changed, Qt::QueuedConnection);
}

void GuestHub::poll()
{
	if (QDateTime::currentMSecsSinceEpoch() - m_iceFetchedMs > 10 * 60 * 1000)
		fetchIce();
	QStringList rooms;
	QVector<QPair<QString, QJsonObject>> tallies;
	{
		std::lock_guard<std::mutex> g(m_lock);
		for (auto it = m_guests.begin(); it != m_guests.end(); ++it) {
			// Tally: the guest's page (or phone) shows when its picture is on air.
			const bool onAir = it->state == Connected && it->video && m_onAirTest && m_onAirTest(it->video);
			if (it->state == Connected && onAir != it->onAir) {
				it->onAir = onAir;
				tallies.append({it.key(), QJsonObject{{"type", "tally"}, {"on", onAir}, {"sid", it->sid}}});
			} else if (it->state != Connected) {
				it->onAir = false;
			}
			if (!it->video && !it->audio) {
				// Shot and strip removed: end the call.
				if (it->peer) {
					it->peer.reset();
					it->state = Waiting;
				}
				continue;
			}
			if (!it->polling) {
				it->polling = true;
				rooms << it.key();
			}
		}
	}
	for (const auto &t : tallies)
		post(t.first, t.second);
	for (const QString &room : rooms) {
		qint64 after = 0;
		{
			std::lock_guard<std::mutex> g(m_lock);
			after = m_guests.value(room).lastSeq;
		}
		QNetworkRequest req(QUrl(QString("%1/rtc/%2/regie?after=%3").arg(m_relay, room).arg(after)));
		req.setTransferTimeout(8000);
		QNetworkReply *r = m_net->get(req);
		connect(r, &QNetworkReply::finished, this, [this, r, room] {
			r->deleteLater();
			const QJsonArray arr = QJsonDocument::fromJson(r->readAll()).array();
			{
				std::lock_guard<std::mutex> g(m_lock);
				auto it = m_guests.find(room);
				if (it == m_guests.end())
					return;
				it->polling = false;
				if (r->error() != QNetworkReply::NoError)
					return;
				if (!it->caughtUp) {
					// Messages left from before the régie started are stale:
					// a waiting guest says hello again every few seconds.
					it->caughtUp = true;
					for (const QJsonValue &v : arr)
						it->lastSeq = std::max(it->lastSeq, qint64(v.toObject().value("seq").toDouble()));
					return;
				}
			}
			for (const QJsonValue &v : arr) {
				const QJsonObject o = v.toObject();
				{
					std::lock_guard<std::mutex> g(m_lock);
					auto it = m_guests.find(room);
					if (it == m_guests.end())
						return;
					const qint64 seq = qint64(o.value("seq").toDouble());
					if (seq <= it->lastSeq)
						continue;
					it->lastSeq = seq;
				}
				handle(room, o.value("msg").toObject());
			}
		});
	}
}

void GuestHub::handle(const QString &room, const QJsonObject &msg)
{
	const QString type = msg.value("type").toString();
	if (type == "hello") {
		const QString name = msg.value("name").toString().left(60);
		const QString sid = msg.value("sid").toString().left(64);
		{
			std::lock_guard<std::mutex> g(m_lock);
			Guest &gs = m_guests[room];
			if (gs.peer && gs.sid == sid && gs.state != Lost)
				return; // same page, already being called
			gs.guestName = name;
			gs.sid = sid;
		}
		emit guestJoined(room, name);
		call(room);
	} else if (type == "answer") {
		std::shared_ptr<GuestPeer> peer;
		{
			std::lock_guard<std::mutex> g(m_lock);
			const Guest gs = m_guests.value(room);
			if (gs.sid == msg.value("sid").toString())
				peer = gs.peer;
		}
		if (peer)
			peer->setAnswer(msg.value("sdp").toString().toStdString());
		// The phone camera films in the format chosen in the régie.
		int h = 0;
		double fps = 0;
		QString sid;
		{
			std::lock_guard<std::mutex> g(m_lock);
			const Guest gs = m_guests.value(room);
			if (gs.video && gs.wantHeight <= 0) {
				// After a restart the choice is in the source's settings.
				obs_data_t *st = obs_source_get_settings(gs.video);
				m_guests[room].wantHeight = int(obs_data_get_int(st, "want_height"));
				m_guests[room].wantFps = obs_data_get_double(st, "want_fps");
				obs_data_release(st);
			}
			h = m_guests.value(room).wantHeight;
			fps = m_guests.value(room).wantFps;
			sid = gs.sid;
		}
		if (peer && h > 0)
			post(room, QJsonObject{{"type", "format"}, {"h", h}, {"fps", fps}, {"sid", sid}});
	} else if (type == "caps") {
		{
			std::lock_guard<std::mutex> g(m_lock);
			auto it = m_guests.find(room);
			if (it == m_guests.end() || it->sid != msg.value("sid").toString())
				return;
			it->capWidth = msg.value("maxW").toInt();
			it->capHeight = msg.value("maxH").toInt();
			it->capFps = msg.value("maxFps").toDouble();
			it->fps = msg.value("fps").toDouble();
		}
		QMetaObject::invokeMethod(this, &GuestHub::changed, Qt::QueuedConnection);
	} else if (type == "bye") {
		bool same = false;
		{
			std::lock_guard<std::mutex> g(m_lock);
			same = m_guests.value(room).sid == msg.value("sid").toString();
		}
		if (same)
			hangUp(room);
	}
}

std::vector<rtc::IceServer> GuestHub::iceServers() const
{
	std::vector<rtc::IceServer> out;
	for (const QJsonValue &v : m_ice.value("iceServers").toArray()) {
		const QJsonObject o = v.toObject();
		QJsonArray urls = o.value("urls").toArray();
		if (o.value("urls").isString())
			urls = {o.value("urls")};
		for (const QJsonValue &u : urls) {
			const QString url = u.toString();
			// libdatachannel: STUN/TURN over UDP or TCP, TLS on 5349/443.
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

bool GuestHub::hasTurn() const
{
	for (const QJsonValue &v : m_ice.value("iceServers").toArray()) {
		const QJsonValue u = v.toObject().value("urls");
		const QJsonArray urls = u.isString() ? QJsonArray{u} : u.toArray();
		for (const QJsonValue &x : urls)
			if (x.toString().startsWith("turn"))
				return true;
	}
	return false;
}

void GuestHub::fetchIce()
{
	m_iceFetchedMs = QDateTime::currentMSecsSinceEpoch();
	QNetworkReply *r = m_net->get(QNetworkRequest(QUrl(m_relay + "/rtc/ice")));
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		if (o.contains("iceServers"))
			m_ice = o;
		else
			m_iceFetchedMs = QDateTime::currentMSecsSinceEpoch() - 9 * 60 * 1000; // retry in a minute
	});
}

void GuestHub::call(const QString &room)
{
	std::shared_ptr<GuestSink> sink;
	int gen = 0;
	bool camera = false;
	std::shared_ptr<GuestPeer> old;
	{
		std::lock_guard<std::mutex> g(m_lock);
		Guest &gs = m_guests[room];
		old = std::move(gs.peer);
		sink = gs.sink;
		camera = gs.camera;
		gen = ++gs.generation;
		gs.state = Calling;
	}
	old.reset(); // a guest who reloads the page gets a fresh call
	QPointer<GuestHub> self(this);
	GuestPeer::Events ev;
	ev.offerReady = [self, room, gen](const std::string &sdp) {
		const QString s = QString::fromStdString(sdp);
		QMetaObject::invokeMethod(
			self.data(),
			[self, room, gen, s] {
				if (!self)
					return;
				QString sid;
				{
					std::lock_guard<std::mutex> g(self->m_lock);
					const Guest gs = self->m_guests.value(room);
					if (gs.generation != gen)
						return;
					sid = gs.sid;
				}
				self->post(room, QJsonObject{{"type", "offer"}, {"sdp", s}, {"sid", sid}});
			},
			Qt::QueuedConnection);
	};
	ev.stateChanged = [self, room, gen](GuestPeer::State st) {
		QMetaObject::invokeMethod(
			self.data(),
			[self, room, gen, st] {
				if (!self)
					return;
				{
					std::lock_guard<std::mutex> g(self->m_lock);
					auto it = self->m_guests.find(room);
					if (it == self->m_guests.end() || it->generation != gen)
						return;
					it->state = st == GuestPeer::Connected  ? Connected
						    : st == GuestPeer::Connecting ? Calling
										  : Lost;
				}
				emit self->changed();
			},
			Qt::QueuedConnection);
	};
	auto peer = std::make_shared<GuestPeer>(iceServers(), sink, ev, camera ? 25000000u : 4000000u);
	{
		std::lock_guard<std::mutex> g(m_lock);
		m_guests[room].peer = peer;
	}
	peer->start();
	emit changed();
}

void GuestHub::requestFormat(const QString &room, int height, double fps)
{
	QString sid;
	bool connected = false;
	{
		std::lock_guard<std::mutex> g(m_lock);
		auto it = m_guests.find(room);
		if (it == m_guests.end())
			return;
		it->wantHeight = height;
		it->wantFps = fps;
		sid = it->sid;
		connected = it->state == Connected || it->state == Calling;
	}
	if (connected && !sid.isEmpty())
		post(room, QJsonObject{{"type", "format"}, {"h", height}, {"fps", fps}, {"sid", sid}});
}

void GuestHub::post(const QString &room, const QJsonObject &msg)
{
	QNetworkRequest req(QUrl(QString("%1/rtc/%2/invite").arg(m_relay, room)));
	req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	QNetworkReply *r = m_net->post(req, QJsonDocument(msg).toJson(QJsonDocument::Compact));
	connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
}

void GuestHub::hangUp(const QString &room)
{
	std::shared_ptr<GuestPeer> peer;
	QString sid;
	{
		std::lock_guard<std::mutex> g(m_lock);
		auto it = m_guests.find(room);
		if (it == m_guests.end())
			return;
		sid = it->sid;
		peer = std::move(it->peer);
		it->state = Waiting;
		++it->generation;
	}
	if (peer)
		post(room, QJsonObject{{"type", "bye"}, {"sid", sid}});
	peer.reset();
	emit changed();
}

void GuestHub::onReturnAudio(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<GuestHub *>(param);
	struct Voice {
		std::shared_ptr<GuestPeer> peer; // null for a phone camera: it hears nothing
		std::vector<float> pcm;          // interleaved stereo
		float gain = 0;                  // the strip's fader and mute in the régie
	};
	std::vector<Voice> voices;
	const size_t frames = data->frames;
	{
		std::lock_guard<std::mutex> g(self->m_lock);
		for (const Guest &gs : self->m_guests) {
			if (!gs.sink || gs.state != Connected)
				continue;
			Voice v;
			v.peer = gs.camera ? nullptr : gs.peer;
			v.pcm.resize(frames * 2);
			gs.sink->takeVoice(v.pcm.data(), frames);
			if (gs.audio && !gs.camera)
				v.gain = obs_source_muted(gs.audio) ? 0.0f : obs_source_get_volume(gs.audio);
			voices.push_back(std::move(v));
		}
	}
	const float *studioL = reinterpret_cast<const float *>(data->data[0]);
	const float *studioR = reinterpret_cast<const float *>(data->data[1]);
	// Each guest: the studio (the retour has no guest in it) plus the other
	// guests, never his own voice, so nobody hears himself come back.
	std::vector<float> l(frames), r(frames);
	for (size_t me = 0; me < voices.size(); ++me) {
		if (!voices[me].peer)
			continue;
		for (size_t i = 0; i < frames; ++i) {
			l[i] = studioL ? studioL[i] : 0.0f;
			r[i] = studioR ? studioR[i] : l[i];
		}
		for (size_t o = 0; o < voices.size(); ++o) {
			if (o == me || voices[o].gain <= 0)
				continue;
			const float gn = voices[o].gain;
			const float *pcm = voices[o].pcm.data();
			for (size_t i = 0; i < frames; ++i) {
				l[i] += gn * pcm[2 * i];
				r[i] += gn * pcm[2 * i + 1];
			}
		}
		for (size_t i = 0; i < frames; ++i) {
			l[i] = std::clamp(l[i], -1.0f, 1.0f);
			r[i] = std::clamp(r[i], -1.0f, 1.0f);
		}
		voices[me].peer->sendAudio(l.data(), r.data(), frames);
	}
}
