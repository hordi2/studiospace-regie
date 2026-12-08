#pragma once
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <memory>

class Remote;
class QNetworkAccessManager;
class QTimer;

// Régie de poche over the internet (4G, another network).
//
// The phone page (https://studiospace.me/telecommande/#<salle>.<code>) and the
// régie meet in a room of the guests' relay, then talk over a WebRTC data
// channel, directly or through TURN. The phone sends the same requests as on
// the Wi-Fi ({"i":1,"m":"POST","p":"/api/couper","pin":"1234"}); the régie
// answers with the JSON ({"i":1,"c":200,"b":"…"}) or, for a picture, a binary
// message: 4 bytes of request number (little endian) then the JPEG.
// The room name (128 random bits) is the key to the room; the 4-digit code is
// still checked on every request, and never goes through the relay.
class RemoteLink : public QObject {
	Q_OBJECT
public:
	explicit RemoteLink(Remote *remote, QObject *parent = nullptr);
	~RemoteLink() override;

	bool enabled() const { return m_on; }
	void setEnabled(bool on);
	QString room() const { return m_room; }
	void newRoom(); // old links stop working
	// https://studiospace.me/telecommande/#tc-….1234
	QString link(const QString &pin) const;
	int phones() const; // connected right now

	static QString defaultPage();

signals:
	void changed();

private:
	struct Phone;
	void poll();
	void fetchIce();
	void handle(const QJsonObject &msg);
	void post(const QJsonObject &msg);
	void request(const QString &sid, const QByteArray &text);
	QString relay() const;

	Remote *m_remote;
	QNetworkAccessManager *m_net;
	QTimer *m_timer;
	QHash<QString, std::shared_ptr<Phone>> m_phones; // by page load (sid)
	QJsonObject m_ice;
	qint64 m_iceAt = 0, m_lastSeq = 0;
	bool m_on = false, m_polling = false, m_caughtUp = false;
	QString m_room;
};
