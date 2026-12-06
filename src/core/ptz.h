#pragma once
#include <obs.h>
#include <QHostAddress>
#include <QObject>
#include <QString>

class QUdpSocket;

// Moving a PTZ camera: through NDI when the picture comes by NDI, or with
// VISCA over the network (Sony / BirdDog / PTZOptics / Panasonic…) for the
// others. Settings are kept with the camera's source.
struct PtzSettings {
	enum Protocol { None, Ndi, ViscaIp, ViscaUdp };
	Protocol protocol = None;
	QString host;
	int port = 52381;
};

class Ptz : public QObject {
	Q_OBJECT
public:
	explicit Ptz(QObject *parent = nullptr);

	static PtzSettings settings(obs_source_t *camera);
	static void setSettings(obs_source_t *camera, const PtzSettings &s);
	static bool isNdi(obs_source_t *camera);
	// Can this camera be moved (NDI PTZ, or VISCA address set)?
	static bool controllable(obs_source_t *camera);
	// Position the camera goes to when a shot is put in preview (-1 = none).
	// Several shots can use one PTZ camera: "Plan large" = 1, "Gros plan" = 2.
	static int shotPreset(obs_source_t *camera, const QString &shot);
	static void setShotPreset(obs_source_t *camera, const QString &shot, int preset);

	void setCamera(obs_source_t *camera); // weak: only read when commands are sent
	void move(float pan, float tilt);     // speeds -1..1, 0 = stop
	void zoom(float speed);               // -1 wide .. 1 tele, 0 = stop
	void preset(int n, bool store);       // n from 0
	void autoFocus();

	// The VISCA bytes for a command (tests and the UDP sender).
	static QByteArray viscaMove(float pan, float tilt);
	static QByteArray viscaZoom(float speed);
	static QByteArray viscaPreset(int n, bool store);
	static QByteArray viscaAutoFocus();

private:
	void sendVisca(const QByteArray &cmd);
	QString m_ndiName;
	PtzSettings m_settings;
	QUdpSocket *m_udp;
	quint32 m_seq = 0;
};
