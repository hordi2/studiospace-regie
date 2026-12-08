#pragma once
#include <QTcpServer>

class Studio;
class Habillage;
class Broadcaster;
class Engine;
class AudioMixer;
class Ptz;
class AutoDirector;
class RemoteLink;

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
	// Optional parts: camera pictures (engine), sound strips (mixer).
	void setEngine(Engine *e) { m_engine = e; }
	void setMixer(AudioMixer *m) { m_mixer = m; }
	void setDirector(AutoDirector *d) { m_director = d; } // voice → shot pairs, for « qui parle »
	// A shot's picture, small JPEG for the phone (n from 1, 0 = programme).
	QByteArray picture(int n, int width);
	// Request handling, also used by the tests.
	QByteArray handle(const QString &method, const QString &path, const QString &pin, int *code);

	// The same régie de poche over the internet (4G): see remotelink.h.
	RemoteLink *link() const { return m_link; }

	~Remote() override;

protected:
	void incomingConnection(qintptr fd) override;

private:
	QByteArray state();
	void syncLevels();
	static void onLevels(void *data, const float magnitude[], const float peak[], const float inputPeak[]);
	struct Tap;
	QVector<Tap *> m_taps;
	Engine *m_engine = nullptr;
	AudioMixer *m_mixer = nullptr;
	AutoDirector *m_director = nullptr;
	Ptz *m_ptz = nullptr;
	Studio *m_studio;
	Habillage *m_h;
	Broadcaster *m_b;
	QString m_pin;
	RemoteLink *m_link = nullptr;
};
