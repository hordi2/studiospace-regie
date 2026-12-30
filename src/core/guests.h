#pragma once
#include <obs.h>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class QNetworkAccessManager;
class QTcpServer;
class QTimer;
class GuestPeer;
struct GuestSink;
namespace rtc {
struct IceServer;
}

// Remote guests ("invités à distance").
//
// Each guest is one link. The guest opens it in a browser (phone or computer),
// the page and the régie meet through a small relay (two HTTP mailboxes per
// link) and then talk directly with WebRTC. The guest's camera becomes a shot
// ("studiospace_guest" source) and the guest's voice a strip of the console
// ("studiospace_guest_audio"), always in the mix like a microphone. The guest
// hears the studio through track 6, the "retour": every sound except guests,
// plus the other guests' voices (never his own: no echo of himself).
namespace guests {
void registerSources();
constexpr int kReturnMix = 5; // libobs mix index of the retour (track 6)
constexpr const char *kVideoId = "studiospace_guest";
constexpr const char *kAudioId = "studiospace_guest_audio";
QString newRoom();
}

class GuestHub : public QObject {
	Q_OBJECT
public:
	enum State { Waiting, Calling, Connected, Lost };
	struct Info {
		QString room;
		QString name;      // shot name in the régie
		QString guestName; // name typed by the guest
		State state = Waiting;
		int width = 0, height = 0;
		bool hasAudio = false;
		bool camera = false; // phone used as a camera (rear lens, no return sound)
		// What the phone page says about its camera (0 = not told yet).
		int capWidth = 0, capHeight = 0; // biggest size the camera can film
		double capFps = 0;               // highest frames per second
		double fps = 0;                  // frames per second it films now
	};

	explicit GuestHub(QObject *parent = nullptr);
	~GuestHub() override;
	static GuestHub *instance();

	QVector<Info> guests() const;
	QString linkFor(const QString &room) const;
	QString linkFor(const QString &room, bool camera) const;
	// mode: "" guest, "camera" phone camera, "micro" phone as a wireless microphone.
	QString linkForMode(const QString &room, const QString &mode) const;
	obs_source_t *videoSource(const QString &room) const; // new reference or null
	static QString stateLabel(State s);

	// Where guests meet the régie. "Cet ordinateur" runs the relay inside
	// the app (port 8787): handy on the same network and for tests.
	static QString defaultRelay();
	static QString defaultPage();
	QString relayUrl() const { return m_relay; }
	QString pageUrl() const { return m_page; }
	bool localRelay() const { return m_localRelay; }
	// True when the relay hands out a TURN server: guests on another network
	// (mobile data, office firewall) then always get through.
	bool hasTurn() const;
	void setRelay(const QString &relay, const QString &page);
	bool useLocalRelay(int port = 8787);

	void hangUp(const QString &room);
	// Phone camera: asks the page for this format (height 720 / 1080 / 2160,
	// frames per second). Kept and sent again each time the phone connects.
	void requestFormat(const QString &room, int height, double fps);
	// Tells whether a guest's picture is on air (set by the régie: the
	// guest is in the programme shot). Without it, nobody is shown on air.
	void setOnAirTest(std::function<bool(obs_source_t *)> test) { m_onAirTest = std::move(test); }
	// A guest shot was added: its voice gets a strip of the console.
	void requestAudio(const QString &room, const QString &name) { emit audioWanted(room, name); }

	// Called by the sources (any thread).
	void attachVideo(const QString &room, obs_source_t *src);
	void detachVideo(const QString &room, obs_source_t *src);
	void attachAudio(const QString &room, obs_source_t *src);
	void detachAudio(const QString &room, obs_source_t *src);

signals:
	void changed();
	void guestJoined(const QString &room, const QString &guestName);
	void audioWanted(const QString &room, const QString &name);

private:
	struct Guest {
		std::shared_ptr<GuestSink> sink;
		std::shared_ptr<GuestPeer> peer;
		obs_source_t *video = nullptr; // not owned, only compared
		obs_source_t *audio = nullptr;
		bool camera = false;
		QString guestName;
		State state = Waiting;
		qint64 lastSeq = 0;
		bool polling = false;
		bool caughtUp = false; // first poll only skips old messages
		QString sid;           // page load of the guest this call is for
		int generation = 0;
		bool onAir = false; // last "à l'antenne" sent to the guest's page
		int wantHeight = 0;  // format asked by the régie (phone camera)
		double wantFps = 0;
		int capWidth = 0, capHeight = 0;
		double capFps = 0, fps = 0;
	};
	void poll();
	void handle(const QString &room, const QJsonObject &msg);
	void call(const QString &room);
	void post(const QString &room, const QJsonObject &msg);
	void fetchIce();
	std::vector<rtc::IceServer> iceServers() const;
	static void onReturnAudio(void *param, size_t mix, struct audio_data *data);

	std::function<bool(obs_source_t *)> m_onAirTest;
	mutable std::mutex m_lock;
	QHash<QString, Guest> m_guests;
	QNetworkAccessManager *m_net;
	QTimer *m_timer;
	QString m_relay, m_page;
	bool m_localRelay = false;
	QTcpServer *m_server = nullptr;
	QJsonObject m_ice;
	qint64 m_iceFetchedMs = 0;
};
