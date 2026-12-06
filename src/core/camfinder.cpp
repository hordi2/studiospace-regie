#include "camfinder.h"
#include <QHostAddress>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUuid>

namespace {
constexpr quint16 kViscaPort = 52380; // Sony's camera search port (control is 52381)
constexpr quint16 kOnvifPort = 3702;  // WS-Discovery
const QHostAddress kOnvifGroup("239.255.255.250");

QByteArray onvifProbe()
{
	const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	return QString("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		       "<e:Envelope xmlns:e=\"http://www.w3.org/2003/05/soap-envelope\" "
		       "xmlns:w=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" "
		       "xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
		       "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\">"
		       "<e:Header><w:MessageID>uuid:%1</w:MessageID>"
		       "<w:To e:mustUnderstand=\"true\">urn:schemas-xmlsoap-org:ws:2005:04:discovery</w:To>"
		       "<w:Action e:mustUnderstand=\"true\">http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</w:Action>"
		       "</e:Header><e:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></e:Body>"
		       "</e:Envelope>")
		.arg(id)
		.toUtf8();
}
} // namespace

CamFinder::CamFinder(QObject *parent) : QObject(parent), m_visca(new QUdpSocket(this)), m_onvif(new QUdpSocket(this))
{
	connect(m_visca, &QUdpSocket::readyRead, this, &CamFinder::read);
	connect(m_onvif, &QUdpSocket::readyRead, this, &CamFinder::read);
}

void CamFinder::search(int ms)
{
	if (m_searching)
		return;
	m_searching = true;
	m_found.clear();
	// Sony answers on the search port itself, others answer to the sender.
	if (m_visca->state() != QAbstractSocket::BoundState &&
	    !m_visca->bind(QHostAddress::AnyIPv4, kViscaPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
		m_visca->bind(QHostAddress::AnyIPv4, 0);
	if (m_onvif->state() != QAbstractSocket::BoundState)
		m_onvif->bind(QHostAddress::AnyIPv4, 0);
	const QByteArray enq("\x02" "ENQ:network\xff\x03", 14);
	// One search per network card: a computer with Wi-Fi and a cable to the
	// cameras' switch finds them on either.
	QList<QHostAddress> broadcasts{QHostAddress::Broadcast};
	for (const QNetworkInterface &nic : QNetworkInterface::allInterfaces())
		if ((nic.flags() & QNetworkInterface::IsUp) && !(nic.flags() & QNetworkInterface::IsLoopBack))
			for (const QNetworkAddressEntry &e : nic.addressEntries())
				if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.broadcast().isNull())
					broadcasts << e.broadcast();
	for (const QHostAddress &b : broadcasts)
		m_visca->writeDatagram(enq, b, kViscaPort);
	const QByteArray probe = onvifProbe();
	m_onvif->writeDatagram(probe, kOnvifGroup, kOnvifPort);
	QTimer::singleShot(ms / 2, this, [this, probe] { m_onvif->writeDatagram(probe, kOnvifGroup, kOnvifPort); });
	QTimer::singleShot(ms, this, [this] {
		m_searching = false;
		emit finished();
	});
}

void CamFinder::read()
{
	for (QUdpSocket *s : {m_visca, m_onvif})
		while (s->hasPendingDatagrams()) {
			const QNetworkDatagram d = s->receiveDatagram();
			const QString from = QHostAddress(d.senderAddress().toIPv4Address()).toString();
			FoundCamera c;
			if (s == m_visca ? parseVisca(d.data(), &c) : parseOnvif(d.data(), from, &c)) {
				if (c.ip.isEmpty())
					c.ip = from;
				add(c);
			}
		}
}

void CamFinder::add(const FoundCamera &c)
{
	for (FoundCamera &f : m_found)
		if (f.ip == c.ip) {
			if (c.kind == "visca") // a PTZ that also speaks ONVIF: keep the PTZ line
				f = c;
			return;
		}
	m_found << c;
}

bool CamFinder::parseVisca(const QByteArray &reply, FoundCamera *cam)
{
	// "\x02MAC:…\xffMODEL:…\xffIPADR:192.168.0.100\xff…NAME:CAM1\xff\x03"
	if (reply.contains("ENQ:"))
		return false; // our own question, heard back
	QString model, ip, name;
	for (const QByteArray &part : reply.split('\xff')) {
		QByteArray p = part;
		while (!p.isEmpty() && (p[0] == '\x02' || p[0] == '\x03'))
			p.remove(0, 1);
		const int colon = p.indexOf(':');
		if (colon <= 0)
			continue;
		const QByteArray key = p.left(colon), value = p.mid(colon + 1).trimmed();
		if (key == "MODEL")
			model = QString::fromLatin1(value);
		else if (key == "IPADR")
			ip = QString::fromLatin1(value);
		else if (key == "NAME")
			name = QString::fromLatin1(value);
	}
	if (ip.isEmpty() && model.isEmpty())
		return false;
	cam->kind = "visca";
	cam->ip = ip;
	cam->model = model;
	cam->name = !name.isEmpty() ? name : !model.isEmpty() ? model : ip;
	return true;
}

bool CamFinder::parseOnvif(const QByteArray &reply, const QString &fromIp, FoundCamera *cam)
{
	const QString x = QString::fromUtf8(reply);
	if (!x.contains("ProbeMatch"))
		return false;
	// Scopes carry the name and model: onvif://www.onvif.org/name/Cam%20Hall
	auto scope = [&x](const QString &what) {
		const QRegularExpressionMatch m =
			QRegularExpression("onvif://www\\.onvif\\.org/" + what + "/([^\\s<]+)").match(x);
		return m.hasMatch() ? QUrl::fromPercentEncoding(m.captured(1).toUtf8()).replace('_', ' ') : QString();
	};
	const QRegularExpressionMatch addr = QRegularExpression("https?://([0-9.]+)[:/]").match(x);
	cam->kind = "onvif";
	cam->ip = addr.hasMatch() ? addr.captured(1) : fromIp;
	cam->model = scope("hardware");
	const QString name = scope("name");
	cam->name = !name.isEmpty() ? name : !cam->model.isEmpty() ? cam->model : cam->ip;
	return true;
}
