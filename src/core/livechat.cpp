#include "livechat.h"
#include "appsettings.h"
#include "ui/i18n.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

LiveChat::LiveChat(QObject *parent)
	: QObject(parent), m_net(new QNetworkAccessManager(this)), m_yt(new QTimer(this)), m_fb(new QTimer(this))
{
	youtubeKey = appsettings::get("chat/youtube_cle").toString();
	youtubeVideo = appsettings::get("chat/youtube_video").toString();
	facebookToken = appsettings::get("chat/facebook_jeton").toString();
	facebookVideo = appsettings::get("chat/facebook_video").toString();
	m_yt->setSingleShot(true);
	connect(m_yt, &QTimer::timeout, this, &LiveChat::pollYouTube);
	m_fb->setInterval(4000);
	connect(m_fb, &QTimer::timeout, this, &LiveChat::pollFacebook);
}

void LiveChat::saveSettings() const
{
	appsettings::set("chat/youtube_cle", youtubeKey);
	appsettings::set("chat/youtube_video", youtubeVideo);
	appsettings::set("chat/facebook_jeton", facebookToken);
	appsettings::set("chat/facebook_video", facebookVideo);
}

QString LiveChat::youtubeId(const QString &s)
{
	static const QRegularExpression re(R"((?:v=|youtu\.be/|/live/|/shorts/|/embed/)([A-Za-z0-9_-]{11}))");
	const auto m = re.match(s);
	if (m.hasMatch())
		return m.captured(1);
	return s.trimmed();
}

void LiveChat::start()
{
	stop();
	m_running = true;
	m_chatId.clear();
	m_pageToken.clear();
	m_status = T("Connexion…");
	if (!youtubeKey.isEmpty() && !youtubeVideo.isEmpty())
		pollYouTube();
	if (!facebookToken.isEmpty() && !facebookVideo.isEmpty()) {
		pollFacebook();
		m_fb->start();
	}
	emit changed();
}

void LiveChat::stop()
{
	m_running = false;
	m_yt->stop();
	m_fb->stop();
	emit changed();
}

void LiveChat::add(const Message &m)
{
	m_messages.append(m);
	emit changed();
}

void LiveChat::pollYouTube()
{
	if (!m_running)
		return;
	QUrl url;
	QUrlQuery q;
	q.addQueryItem("key", youtubeKey);
	if (m_chatId.isEmpty()) {
		// First the chat of the video, then its messages.
		url = QUrl("https://www.googleapis.com/youtube/v3/videos");
		q.addQueryItem("part", "liveStreamingDetails");
		q.addQueryItem("id", youtubeId(youtubeVideo));
	} else {
		url = QUrl("https://www.googleapis.com/youtube/v3/liveChat/messages");
		q.addQueryItem("liveChatId", m_chatId);
		q.addQueryItem("part", "snippet,authorDetails");
		if (!m_pageToken.isEmpty())
			q.addQueryItem("pageToken", m_pageToken);
	}
	url.setQuery(q);
	QNetworkReply *r = m_net->get(QNetworkRequest(url));
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		int next = 5000;
		if (o.contains("error")) {
			m_status = "YouTube : " + o["error"].toObject()["message"].toString();
			next = 15000;
		} else if (m_chatId.isEmpty()) {
			const QJsonArray items = o["items"].toArray();
			m_chatId = items.isEmpty() ? QString()
						   : items[0].toObject()["liveStreamingDetails"].toObject()["activeLiveChatId"].toString();
			m_status = m_chatId.isEmpty() ? T("YouTube : pas de chat en direct sur cette vidéo pour l'instant")
						      : T("YouTube connecté");
			next = m_chatId.isEmpty() ? 15000 : 200;
		} else {
			m_pageToken = o["nextPageToken"].toString();
			next = qBound(2000, o["pollingIntervalMillis"].toInt(5000), 20000);
			for (const QJsonValue &v : o["items"].toArray()) {
				const QJsonObject it = v.toObject();
				if (m_seen.contains(it["id"].toString()))
					continue;
				m_seen.insert(it["id"].toString());
				const QJsonObject sn = it["snippet"].toObject();
				const QString text = sn["displayMessage"].toString();
				if (text.isEmpty())
					continue;
				add({"YouTube", it["authorDetails"].toObject()["displayName"].toString(), text,
				     QDateTime::fromString(sn["publishedAt"].toString(), Qt::ISODate).toLocalTime()});
			}
		}
		emit changed();
		if (m_running)
			m_yt->start(next);
	});
}

void LiveChat::pollFacebook()
{
	if (!m_running)
		return;
	QUrl url(QString("https://graph.facebook.com/v21.0/%1/comments").arg(facebookVideo.trimmed()));
	QUrlQuery q;
	q.addQueryItem("access_token", facebookToken);
	q.addQueryItem("order", "reverse_chronological");
	q.addQueryItem("live_filter", "no_filter");
	q.addQueryItem("fields", "id,from{name},message,created_time");
	q.addQueryItem("limit", "50");
	url.setQuery(q);
	QNetworkReply *r = m_net->get(QNetworkRequest(url));
	connect(r, &QNetworkReply::finished, this, [this, r] {
		r->deleteLater();
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		if (o.contains("error")) {
			m_status = "Facebook : " + o["error"].toObject()["message"].toString();
			emit changed();
			return;
		}
		QVector<Message> fresh;
		for (const QJsonValue &v : o["data"].toArray()) {
			const QJsonObject c = v.toObject();
			if (m_seen.contains(c["id"].toString()))
				continue;
			m_seen.insert(c["id"].toString());
			const QString name = c["from"].toObject()["name"].toString();
			fresh.prepend({"Facebook", name.isEmpty() ? T("Spectateur") : name, c["message"].toString(),
				       QDateTime::fromString(c["created_time"].toString(), Qt::ISODate).toLocalTime()});
		}
		for (const Message &m : fresh)
			add(m);
		if (m_status.isEmpty() || m_status.startsWith("Facebook") || m_status == T("Connexion…"))
			m_status = T("Facebook connecté");
		emit changed();
	});
}
