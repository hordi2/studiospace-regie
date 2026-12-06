#include "remote.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "habillage.h"
#include "studio.h"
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

QByteArray Remote::state() const
{
	QJsonArray shots;
	for (const Shot &sh : m_studio->shots())
		shots.append(QJsonObject{{"nom", sh.name}, {"sous", sh.subtitle}});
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
					 {"direct", m_b->streaming()},
					 {"enregistrement", m_b->recording()}})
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
