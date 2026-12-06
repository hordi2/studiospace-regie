#pragma once
#include <QTcpServer>

class Studio;
class Habillage;
class Broadcaster;

// Télécommande: a small web server on the local network. A phone or tablet
// opens the page (QR code in the régie) and drives the shots, the cut, the
// graphics and the recording. Stream Deck, Companion or any controller can
// call the same plain addresses, e.g. GET /api/cut?pin=1234.
// A 4-digit code protects it; nothing leaves the local network.
class Remote : public QTcpServer {
	Q_OBJECT
public:
	static constexpr quint16 kPort = 8788;
	Remote(Studio *studio, Habillage *habillage, Broadcaster *broadcaster, QObject *parent = nullptr);

	bool setEnabled(bool on, QString *why = nullptr);
	bool enabled() const { return isListening(); }
	QString pin() const { return m_pin; }
	void newPin();
	// http://<address on the network>:8788/?pin=1234
	QString url() const;
	// Request handling, also used by the tests.
	QByteArray handle(const QString &method, const QString &path, const QString &pin, int *code);

protected:
	void incomingConnection(qintptr fd) override;

private:
	QByteArray state() const;
	Studio *m_studio;
	Habillage *m_h;
	Broadcaster *m_b;
	QString m_pin;
};
