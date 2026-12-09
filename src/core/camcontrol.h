#pragma once
#include <obs.h>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QUrl>
#include <functional>

class QJsonObject;

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// What the régie knows about a cinema camera driven over the network:
// exposure, colour, lens, recording on its own card, card and battery.
struct CamState {
	bool online = false;
	QString product, message;       // model name, or why it is not reachable
	int iso = 0;
	QList<int> isos;
	int gain = 0;                   // dB (studio cameras)
	QList<int> gains;
	int whiteBalance = 5600;        // Kelvin
	int wbMin = 2500, wbMax = 10000;
	int tint = 0, tintMin = -50, tintMax = 50;
	bool shutterAngleMode = true;   // angle (180°) or speed (1/50)
	double shutterAngle = 180;
	int shutterSpeed = 50;
	QList<double> angles;
	QList<int> speeds;
	double iris = 0;                // f-stop, 0 = unknown
	double irisMin = 0, irisMax = 0;
	bool irisControllable = false;
	double nd = 0;                  // stops
	QList<double> nds;
	double focus = 0.5;             // 0..1
	bool focusControllable = false;
	bool recording = false;
	QString card;                   // active card name
	int remainingS = -1;            // record time left on the card
	int batteryPct = -1;            // -1 = unknown / mains
	QString power;                  // Battery, AC, USB, POE…
	bool lut = false;               // display LUT on the camera's monitor
	QString codec, timecode;
};

// One camera. Brands: "blackmagic" (REST API), "canon" (XC protocol),
// "sony" (Camera Remote SDK), "demo" (a pretend camera for tests).
class CameraLink : public QObject {
	Q_OBJECT
public:
	static CameraLink *create(const QString &brand, const QString &host, QObject *parent = nullptr);
	static QStringList brands();               // ids
	static QString brandLabel(const QString &id);

	QString brand() const { return m_brand; }
	QString host() const { return m_host; }
	const CamState &state() const { return m_state; }

	// key: iso, gain, wb, tint, shutterAngle, shutterSpeed, iris, nd, focus, lut
	virtual void set(const QString &key, const QVariant &value) = 0;
	virtual void record(bool on) = 0;
	virtual void autoFocus() {}
	virtual void autoWhiteBalance() {}
	virtual void refresh() {}

signals:
	void changed();

protected:
	CameraLink(const QString &brand, const QString &host, QObject *parent)
		: QObject(parent), m_brand(brand), m_host(host) {}
	QString m_brand, m_host;
	CamState m_state;
};

// Blackmagic cameras (URSA Broadcast G2, Studio Camera 4K/6K, Cinema
// Camera 6K, PYXIS, URSA Cine, Micro Studio 4K G2): REST API of the camera,
// turned on in Blackmagic Camera Setup > Network access (Web media manager).
class BlackmagicLink : public CameraLink {
	Q_OBJECT
public:
	BlackmagicLink(const QString &host, QObject *parent);
	void set(const QString &key, const QVariant &value) override;
	void record(bool on) override;
	void autoFocus() override;
	void autoWhiteBalance() override;
	void refresh() override;

private:
	void get(const QString &path, std::function<void(const QJsonObject &)> done);
	void send(const QByteArray &verb, const QString &path, const QJsonObject &body);
	QString base() const;
	QNetworkAccessManager *m_net;
	QTimer *m_timer;
	int m_ticks = 0;
	int m_failures = 0;
};

// A pretend camera: answers like a real one, for tests and demonstrations.
class DemoCameraLink : public CameraLink {
	Q_OBJECT
public:
	DemoCameraLink(const QString &host, QObject *parent);
	void set(const QString &key, const QVariant &value) override;
	void record(bool on) override;
	void autoFocus() override;
	void autoWhiteBalance() override;

private:
	QTimer *m_timer;
};

// Canon (XC protocol over HTTP, /-wvhttp-01-/): EOS C80, C400, XF605 and the
// CR-N / CR-X PTZ cameras. info.cgi reads everything, control.cgi writes.
// Address "192.168.1.50" or "user:password@192.168.1.50" (Digest, as set in
// the camera's network settings). Gain in dB, iris in f-stops, ND, Kelvin,
// one-shot AF and AWB, recording on the card (f.rec) and card time left.
class CanonLink : public CameraLink {
	Q_OBJECT
public:
	CanonLink(const QString &host, QObject *parent);
	void set(const QString &key, const QVariant &value) override;
	void record(bool on) override;
	void autoFocus() override;
	void autoWhiteBalance() override;
	void refresh() override;

private:
	QUrl url(const QString &cgi, const QString &query = {}) const;
	void control(const QString &query);
	void parse(const QByteArray &body);
	QNetworkAccessManager *m_net;
	QTimer *m_timer;
	QString m_user, m_password, m_address;
	int m_failures = 0;
	bool m_busy = false;
	QList<int> m_irisList;   // f × 100, from c.1.me.diaphragm.list
	QList<int> m_kelvins;
};

// Canon (XC protocol) and Sony (Camera Remote SDK): the camera is known but
// its control needs the maker's kit, which is not in this build yet.
class PendingCameraLink : public CameraLink {
	Q_OBJECT
public:
	PendingCameraLink(const QString &brand, const QString &host, QObject *parent);
	void set(const QString &, const QVariant &) override {}
	void record(bool) override {}
};

// Looks for cinema cameras on the local network (every /24 the computer is
// on): Blackmagic (REST API answers /control/api/v1/system/product) and Canon
// (XC answers /-wvhttp-01-/info.cgi, even with 401 when it wants a password).
// STUDIOSPACE_CAMERAS_TEST="host:port,…" replaces the scan, for tests.
struct FoundCine {
	QString brand, host, name;
};
class CineFinder : public QObject {
	Q_OBJECT
public:
	explicit CineFinder(QObject *parent = nullptr);
	void search();
	bool searching() const { return m_pending > 0 || !m_queue.isEmpty(); }
	const QList<FoundCine> &found() const { return m_found; }
	int progress() const; // 0..100
signals:
	void foundOne(const FoundCine &cam);
	void finished();

private:
	void next();
	void probe(const QString &host);
	QNetworkAccessManager *m_net;
	QStringList m_queue;
	int m_total = 0, m_pending = 0;
	QList<FoundCine> m_found;
};

// Which camera each picture comes from, kept with the camera's source.
namespace camcontrol {
struct Address {
	QString brand; // "" = not driven
	QString host;
};
Address address(obs_source_t *source);
void setAddress(obs_source_t *source, const Address &a);
// One link per source, made on first use and kept while the address is the same.
CameraLink *link(obs_source_t *source);
// Text for the card time: "1 h 12", "38 min", "—".
QString remaining(int seconds);

// Saved looks for the cameras: exposure, colour and LUT in one click.
struct Preset {
	QString name;
	bool builtIn = false;
	int iso = 0;              // 0 = leave as is
	int whiteBalance = 0;     // 0 = leave as is
	int tint = 0;
	bool angleMode = true;
	double shutterAngle = 0;  // 0 = leave as is
	int shutterSpeed = 0;
	double nd = -1;           // -1 = leave as is
	int lut = -1;             // -1 leave, 0 off, 1 on
};
QList<Preset> presets();               // built-in first, then the user's
void savePreset(const QString &name, const CamState &from);
void removePreset(const QString &name); // the user's only
void applyPreset(CameraLink *cam, const Preset &p);
}
