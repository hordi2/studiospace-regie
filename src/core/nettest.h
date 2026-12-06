#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;

// Measures how fast this computer can send, before the live: a few parallel
// uploads to a public speed-test server, for about ten seconds. A live needs
// steady sending speed, and every platform is a separate stream.
class NetTest : public QObject {
	Q_OBJECT
public:
	explicit NetTest(QObject *parent = nullptr);
	void start();
	bool running() const { return !m_replies.isEmpty(); }

signals:
	void progress(int percent);
	// upKbps = 0 when the test failed (then error says why).
	void finished(double upKbps, const QString &error);

private:
	void finish();

	QNetworkAccessManager *m_net;
	QVector<QNetworkReply *> m_replies;
	QVector<qint64> m_sent;
	QElapsedTimer m_clock;
	qint64 m_startMs = 0; // first bytes out: the connection set-up is not counted
	bool m_done = false;
};
