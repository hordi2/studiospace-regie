#pragma once
#include <QObject>
#include <QString>
#include <QVector>

class QUdpSocket;

// Finds the network cameras around, without typing any address: PTZ cameras
// that answer the VISCA-over-IP search (Sony, BirdDog, PTZOptics, Avonic…)
// and IP cameras that answer ONVIF (most surveillance and PTZ cameras).
// NDI cameras are found by NDI itself (ndi::sources()).
struct FoundCamera {
	QString kind;  // "visca" or "onvif"
	QString ip;
	QString name;  // camera name, or model, or the IP
	QString model;
};

class CamFinder : public QObject {
	Q_OBJECT
public:
	explicit CamFinder(QObject *parent = nullptr);
	void search(int ms = 3000);
	bool searching() const { return m_searching; }
	const QVector<FoundCamera> &found() const { return m_found; }

	// Reply parsers (also used by the tests).
	static bool parseVisca(const QByteArray &reply, FoundCamera *cam);
	static bool parseOnvif(const QByteArray &reply, const QString &fromIp, FoundCamera *cam);

signals:
	void finished();

private:
	void read();
	void add(const FoundCamera &c);

	QUdpSocket *m_visca, *m_onvif;
	QVector<FoundCamera> m_found;
	bool m_searching = false;
};
