#pragma once
#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QVector>

class QNetworkAccessManager;
class QTimer;

// Comments of the live, read in the régie: YouTube (live chat of a video,
// with a free YouTube Data API key) and Facebook (comments of a live video,
// with a page token). New messages arrive every few seconds.
class LiveChat : public QObject {
	Q_OBJECT
public:
	struct Message {
		QString platform; // "YouTube", "Facebook"
		QString author;
		QString text;
		QDateTime time;
	};
	explicit LiveChat(QObject *parent = nullptr);

	// Settings, kept on this computer (reglages.ini).
	QString youtubeKey, youtubeVideo, facebookToken, facebookVideo;
	void saveSettings() const;

	void start();
	void stop();
	bool running() const { return m_running; }
	const QVector<Message> &messages() const { return m_messages; }
	QString status() const { return m_status; }
	// Video id from a YouTube address (watch?v=, youtu.be/, /live/) or the id itself.
	static QString youtubeId(const QString &urlOrId);
	void add(const Message &m); // also used by the tests

signals:
	void changed();

private:
	void pollYouTube();
	void pollFacebook();
	QNetworkAccessManager *m_net;
	QTimer *m_yt, *m_fb;
	bool m_running = false;
	QString m_chatId, m_pageToken, m_status;
	QSet<QString> m_seen;
	QVector<Message> m_messages;
};
