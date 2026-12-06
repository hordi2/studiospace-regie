#include "nettest.h"
#include "ui/i18n.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTimer>

namespace {
constexpr int kStreams = 4;                     // parallel uploads, like several platforms at once
constexpr qint64 kBytes = 25 * 1024 * 1024;     // per upload; the clock usually stops first
constexpr int kSeconds = 10;
const char *kUrl = "https://speed.cloudflare.com/__up";
} // namespace

NetTest::NetTest(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

void NetTest::start()
{
	if (running())
		return;
	m_done = false;
	m_startMs = 0;
	m_sent = QVector<qint64>(kStreams, 0);
	// Random bytes: nothing on the way can compress them.
	QByteArray body(int(kBytes), Qt::Uninitialized);
	QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(body.data()), body.size() / 4);
	m_clock.start();
	for (int i = 0; i < kStreams; ++i) {
		const QByteArray url = qgetenv("STUDIOSPACE_NETTEST_URL"); // tests: a local server
		QNetworkRequest req{QUrl(url.isEmpty() ? QString(kUrl) : QString::fromUtf8(url))};
		req.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
		QNetworkReply *r = m_net->post(req, body);
		m_replies << r;
		connect(r, &QNetworkReply::uploadProgress, this, [this, i](qint64 sent, qint64) {
			if (!m_startMs && sent > 0)
				m_startMs = m_clock.elapsed();
			m_sent[i] = sent;
			emit progress(int(std::min<qint64>(99, m_clock.elapsed() / (kSeconds * 10))));
		});
		connect(r, &QNetworkReply::finished, this, [this, r] {
			bool all = true;
			for (QNetworkReply *x : m_replies)
				all = all && x->isFinished();
			if (all || r->error() == QNetworkReply::NoError)
				finish();
		});
	}
	QTimer::singleShot(kSeconds * 1000, this, &NetTest::finish);
}

void NetTest::finish()
{
	if (m_done || m_replies.isEmpty())
		return;
	m_done = true;
	const qint64 ms = m_clock.elapsed() - m_startMs;
	qint64 bytes = 0;
	for (qint64 b : m_sent)
		bytes += b;
	QString error;
	for (QNetworkReply *r : m_replies)
		if (r->isFinished() && r->error() != QNetworkReply::NoError && error.isEmpty())
			error = r->errorString();
	const QVector<QNetworkReply *> replies = m_replies;
	m_replies.clear();
	for (QNetworkReply *r : replies) {
		r->disconnect(this);
		r->abort();
		r->deleteLater();
	}
	// Less than 256 KB sent: no usable measure.
	const double kbps = (m_startMs && ms > 500 && bytes > 256 * 1024) ? bytes * 8.0 / ms : 0;
	emit finished(kbps, kbps > 0 ? QString() : (error.isEmpty() ? T("Pas de réponse du serveur de test.") : error));
}
