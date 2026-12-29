#include "broadcaster.h"
#include "vertical.h"
#include "appsettings.h"
#include "ui/i18n.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
#include <initializer_list>

static QString firstEncoder(std::initializer_list<const char *> ids)
{
	for (const char *id : ids)
		if (obs_encoder_get_display_name(id))
			return QString::fromUtf8(id);
	return {};
}

static obs_data_t *videoSettings(const QString &id, int kbps, bool recording);

QVector<PlatformPreset> Broadcaster::presets()
{
	return {
		{"youtube", "YouTube", "rtmps://a.rtmps.youtube.com:443/live2",
		 T("YouTube Studio › Passer au direct › Clé de diffusion")},
		{"facebook", "Facebook", "rtmps://live-api-s.facebook.com:443/rtmp/",
		 T("Facebook › Vidéo en direct › Logiciel de streaming › Clé")},
		{"instagram", "Instagram", "",
		 T("Instagram › Direct › Logiciel de diffusion : copier l'URL du serveur et la clé")},
		{"tiktok", "TikTok", "", T("TikTok LIVE › Clé de diffusion : copier l'URL du serveur et la clé")},
		{"twitch", "Twitch", "rtmp://live.twitch.tv/app",
		 T("Twitch › Tableau de bord des créateurs › Paramètres › Stream › Clé de stream principale")},
		{"kick", "Kick", "",
		 T("Kick › Tableau de bord › Paramètres › Stream : copier l'URL du flux et la clé")},
		{"linkedin", "LinkedIn", "",
		 T("LinkedIn › Événement en direct › Outil de diffusion personnalisé : copier l'URL et la clé")},
		{"x", "X", "", T("X › Media Studio › Producer › Source : copier l'URL RTMP et la clé")},
		{"vimeo", "Vimeo", "", T("Vimeo › Événement en direct › Configurer › RTMP : copier l'URL et la clé")},
		{"custom", T("Autre serveur RTMP"), "", T("Adresse rtmp:// ou rtmps:// et clé fournies par la plateforme")},
		{"srt", T("Autre régie ou serveur (SRT)"), "srt://",
		 T("Adresse srt://ip:port fournie par l'autre régie (vMix, OBS, serveur SRT). Clé = streamid, facultative")},
		{"whip", T("WebRTC (WHIP)"), "https://",
		 T("Adresse WHIP https://… (Cloudflare, Dolby, Millicast, serveur WebRTC). Clé = jeton, facultatif")},
	};
}

QString Destination::protocol() const
{
	const QString s = server.trimmed().toLower();
	if (s.startsWith("srt://"))
		return "srt";
	if (s.startsWith("rist://"))
		return "rist";
	if (s.startsWith("http://") || s.startsWith("https://"))
		return "whip";
	return "rtmp";
}

bool Destination::ready() const
{
	const QString s = server.trimmed();
	if (!enabled || s.isEmpty() || s.endsWith("://"))
		return false;
	return protocol() != "rtmp" || !key.isEmpty();
}

static bool hasOutputType(const char *id)
{
	const char *t = nullptr;
	for (size_t i = 0; obs_enum_output_types(i, &t); ++i)
		if (strcmp(t, id) == 0)
			return true;
	return false;
}

Broadcaster::Broadcaster(QObject *parent) : QObject(parent)
{
	m_recordFolder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
	if (m_recordFolder.isEmpty() || !QFileInfo(QFileInfo(m_recordFolder).absolutePath()).isDir())
		m_recordFolder = QDir::homePath();
	m_recordFolder += "/StudioSpace";
	// Hardware encoders first: the computer keeps its power for the cameras.
	m_avcId = firstEncoder({"com.apple.videotoolbox.videoencoder.ave.avc", "obs_nvenc_h264_tex", "jim_nvenc",
				"h264_texture_amf", "obs_qsv11_v2", "obs_x264"});
	m_videoEncoderId = m_avcId;
	// HDR programme: 10-bit HEVC for the recording and for YouTube; the other
	// platforms (H.264 only) get an SDR copy of the programme.
	const QString hevc = firstEncoder({"com.apple.videotoolbox.videoencoder.ave.hevc", "obs_nvenc_hevc_tex",
					   "h265_texture_amf", "obs_qsv11_hevc"});
	obs_video_info ovi = {};
	m_hdr = obs_get_video_info(&ovi) &&
		(ovi.colorspace == VIDEO_CS_2100_PQ || ovi.colorspace == VIDEO_CS_2100_HLG) && !hevc.isEmpty();
	if (m_hdr)
		m_videoEncoderId = hevc;
	m_stats = new QTimer(this);
	connect(m_stats, &QTimer::timeout, this, &Broadcaster::pollStats);
}

Broadcaster::~Broadcaster()
{
	stopStreaming();
	stopRecording();
	stopMoments();
	for (Destination &d : m_dest)
		releaseOutput(d);
	releaseFormats();
	obs_encoder_release(m_venc);
	for (obs_encoder_t *e : m_scaled)
		obs_encoder_release(e);
	for (obs_encoder_t *e : m_sdrEnc)
		obs_encoder_release(e);
	if (m_sdrView) {
		obs_view_remove(m_sdrView);
		obs_view_destroy(m_sdrView);
	}
	obs_encoder_release(m_aenc);
	obs_encoder_release(m_whipVenc);
	obs_encoder_release(m_opus);
	obs_encoder_release(m_recVenc);
	obs_encoder_release(m_recAenc);
	obs_output_release(m_recOutput);
	obs_output_release(m_recVOutput);
	for (obs_encoder_t *&e : m_trackAenc) {
		obs_encoder_release(e);
		e = nullptr;
	}
	releaseVerticalEncoders();
}

void Broadcaster::setVertical(Vertical *v)
{
	m_vertical = v;
	// The vertical picture's encoders read its video output: drop them when
	// it is switched off.
	connect(v, &Vertical::changed, this, [this] {
		if (!m_vertical->enabled())
			releaseVerticalEncoders();
	});
}

void Broadcaster::releaseVerticalEncoders()
{
	obs_encoder_release(m_vvenc);
	obs_encoder_release(m_recVVenc);
	m_vvenc = m_recVVenc = nullptr;
}

bool Broadcaster::ensureVertical(QString *error)
{
	if (!m_vertical) {
		if (error)
			*error = T("Le format vertical n'est pas disponible.");
		return false;
	}
	m_vertical->setEnabled(true);
	if (!m_vertical->video()) {
		if (error)
			*error = T("Le format vertical n'a pas démarré.");
		return false;
	}
	return true;
}

Vertical *Broadcaster::formatPicture(const QString &format)
{
	if (format == "9:16")
		return m_vertical;
	if (!m_vertical || (format != "1:1" && format != "4:5" && format != "4:3"))
		return nullptr;
	Vertical *&v = m_formats[format];
	if (!v) {
		const int rw = format == "1:1" ? 1 : 4, rh = format == "1:1" ? 1 : (format == "4:3" ? 3 : 5);
		v = m_vertical->sibling(rw, rh, this);
		// Same framing as the 9:16 picture, chosen once in « Vertical ».
		connect(m_vertical, &Vertical::changed, v, [this, v] { v->setFraming(m_vertical->framing()); });
	}
	return v;
}

obs_encoder_t *Broadcaster::formatEncoder(const QString &format, QString *error)
{
	if (format == "9:16") {
		if (!m_vvenc && ensureVertical(error)) {
			obs_data_t *s = videoSettings(m_avcId, qMin(m_videoKbps, 6000), false);
			m_vvenc = obs_video_encoder_create(m_avcId.toUtf8().constData(), "StudioSpace vidéo verticale", s,
							   nullptr);
			obs_data_release(s);
			obs_encoder_set_video(m_vvenc, m_vertical->video());
		}
		return m_vvenc;
	}
	Vertical *v = formatPicture(format);
	if (!v) {
		if (error)
			*error = T("Ce format n'est pas disponible.");
		return nullptr;
	}
	obs_encoder_t *&e = m_fmtEnc[format];
	if (!e) {
		v->setEnabled(true);
		if (!v->video()) {
			if (error)
				*error = T("Ce format n'a pas démarré.");
			return nullptr;
		}
		obs_data_t *s = videoSettings(m_avcId, qMin(m_videoKbps, 6000), false);
		const QString name = "StudioSpace vidéo " + format;
		e = obs_video_encoder_create(m_avcId.toUtf8().constData(), name.toUtf8().constData(), s, nullptr);
		obs_data_release(s);
		if (e)
			obs_encoder_set_video(e, v->video());
	}
	return e;
}

void Broadcaster::releaseFormats()
{
	// The square and 4:5 pictures cost graphics power: off when the live stops.
	for (obs_encoder_t *e : m_fmtEnc)
		obs_encoder_release(e);
	m_fmtEnc.clear();
	for (Vertical *v : m_formats)
		v->setEnabled(false);
}

// Bitrate one destination sends at live quality `kbps`, sound included.
static int destinationKbps(const Destination &d, int maxHeight, int kbps, int programHeight)
{
	int video = kbps;
	if (d.reframed())
		video = qMin(kbps, 6000); // 9:16, 1:1 and 4:5 pictures are 1080 wide at most
	else if (maxHeight > 0 && programHeight > maxHeight)
		video = qMin(kbps, maxHeight >= 1080 ? 6000 : 4000);
	return video + 160;
}

LivePlan Broadcaster::recommend(double upKbps) const
{
	LivePlan plan;
	plan.upKbps = upKbps;
	obs_video_info ovi = {};
	const int progH = obs_get_video_info(&ovi) ? int(ovi.output_height) : 1080;
	// Keep a quarter of the line free: speed varies during a live.
	const double budget = upKbps * 0.75;
	// Candidates from best to lowest: a height cap for the full-picture
	// platforms (0 = none) and the live quality. A 4K picture below 15 Mb/s
	// or a 1080p one below 6 Mb/s looks worse than the size below.
	struct Step {
		int cap, kbps;
	};
	QVector<Step> steps;
	if (progH > 1080)
		steps = {{0, 35000}, {0, 25000}, {0, 15000}, {1080, 6000}, {720, 3000}};
	else if (progH > 720)
		steps = {{0, 9000}, {0, 6000}, {720, 3000}};
	else
		steps = {{0, 6000}, {0, 3000}};
	auto total = [&](const QVector<int> &heights, int k) {
		int t = 0;
		for (int i = 0; i < m_dest.size(); ++i)
			if (heights[i] >= 0)
				t += destinationKbps(m_dest[i], heights[i], k, progH);
		return t;
	};
	QVector<int> base;
	for (const Destination &d : m_dest)
		base << (d.enabled ? d.maxHeight : -1);
	QVector<int> heights = base;
	for (const Step &st : steps) {
		heights = base;
		if (st.cap)
			for (int i = 0; i < m_dest.size(); ++i)
				if (heights[i] >= 0 && !m_dest[i].reframed() && (heights[i] == 0 || heights[i] > st.cap))
					heights[i] = st.cap;
		plan.kbps = st.kbps;
		if (total(heights, st.kbps) <= budget)
			break;
		plan.kbps = 0;
	}
	const int lowest = steps.last().kbps;
	if (!plan.kbps) {
		// Too many platforms for this line: the last ones in the list (the
		// list is in order of importance) are advised off.
		plan.kbps = lowest;
		plan.fits = false;
		for (int i = m_dest.size() - 1; i > 0 && total(heights, plan.kbps) > budget; --i)
			if (heights[i] >= 0 && std::count_if(heights.begin(), heights.end(), [](int h) { return h >= 0; }) > 1)
				heights[i] = -1;
	}
	plan.maxHeight = heights;
	for (int i = 0; i < m_dest.size(); ++i)
		plan.destKbps << (heights[i] >= 0 ? destinationKbps(m_dest[i], heights[i], plan.kbps, progH) : 0);
	plan.totalKbps = total(heights, plan.kbps);
	return plan;
}

void Broadcaster::applyPlan(const LivePlan &plan)
{
	for (int i = 0; i < m_dest.size() && i < plan.maxHeight.size(); ++i) {
		Destination &d = m_dest[i];
		if (m_streaming && d.output && obs_output_active(d.output))
			continue; // on air: changed at the next live
		if (plan.maxHeight[i] >= 0)
			d.maxHeight = plan.maxHeight[i];
		else if (d.enabled && !plan.fits) {
			d.enabled = false;
			d.status = "Désactivée";
		}
	}
	setVideoKbps(plan.kbps);
	emit stateChanged();
}

QString Broadcaster::encoderLabel() const
{
	if (m_videoEncoderId.isEmpty())
		return T("Aucun encodeur");
	const bool hw = m_videoEncoderId != "obs_x264";
	return QString::fromUtf8(obs_encoder_get_display_name(m_videoEncoderId.toUtf8().constData())) +
	       (hw ? T(" · matériel") : T(" · logiciel"));
}

void Broadcaster::addDestination(const QString &platform)
{
	for (const PlatformPreset &p : presets())
		if (p.id == platform) {
			Destination d;
			d.platform = p.id;
			d.name = p.label;
			d.server = p.server;
			d.format = p.id == "tiktok" ? "9:16" : "16:9"; // TikTok lives are vertical
			d.maxHeight = defaultMaxHeight(p.id);
			d.status = "Prêt";
			m_dest.push_back(d);
			emit stateChanged();
			return;
		}
}

void Broadcaster::removeDestination(int i)
{
	if (i < 0 || i >= m_dest.size())
		return;
	releaseOutput(m_dest[i]);
	m_dest.removeAt(i);
	emit stateChanged();
}

static obs_data_t *videoSettings(const QString &id, int kbps, bool recording)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "rate_control", recording ? "VBR" : "CBR");
	obs_data_set_int(s, "bitrate", kbps);
	// "Retard le plus court": a key image every second (the platforms' players
	// start closer to the live) and no images held back by the encoder.
	const bool fast = !recording && Broadcaster::fastLive();
	obs_data_set_int(s, "keyint_sec", fast ? 1 : 2);
	const bool hevc = id.contains("hevc") || id.contains("h265");
	obs_video_info ovi = {};
	const bool tenBit = obs_get_video_info(&ovi) && ovi.output_format == VIDEO_FORMAT_P010;
	obs_data_set_string(s, "profile", hevc ? (tenBit ? "main10" : "main") : "high");
	if (id == "obs_x264") {
		obs_data_set_string(s, "preset", "veryfast");
		obs_data_set_string(s, "tune", "zerolatency");
	} else if (id.contains("nvenc")) {
		obs_data_set_string(s, "preset", "p5");
		obs_data_set_string(s, "preset2", "p5"); // older NVENC plugin
	}
	if (fast) {
		if (id.contains("videotoolbox")) {
			obs_data_set_bool(s, "bframes", false);
		} else if (id.contains("qsv")) {
			obs_data_set_int(s, "bframes", 0);
			obs_data_set_string(s, "latency", "ultra-low");
		} else if (id != "obs_x264") { // NVENC, AMD (x264: zerolatency already)
			obs_data_set_int(s, "bf", 0);
			obs_data_set_bool(s, "lookahead", false);
		}
	}
	return s;
}

bool Broadcaster::fastLive()
{
	return appsettings::get("diffusion/delai_court", true).toBool();
}

void Broadcaster::setFastLive(bool on)
{
	appsettings::set("diffusion/delai_court", on);
	if (!streaming())
		setVideoKbps(m_videoKbps); // encoders take the new settings now
}

int Broadcaster::defaultMaxHeight(const QString &platform)
{
	// YouTube and private servers take 4K; the social networks stop at 1080p.
	if (platform == "youtube" || platform == "custom" || platform == "srt" || platform == "whip")
		return 0;
	return platform == "x" ? 720 : 1080; // X takes 720p (1080p for Premium only)
}

// Bitrate for a picture scaled down to `height`, never above the live setting.
static int scaledKbps(int height, int liveKbps)
{
	return qMin(liveKbps, height >= 1080 ? 6000 : 4000);
}

// HDR goes only where it is understood (YouTube takes HEVC HDR; a private
// server or another régie decides for itself).
static bool takesHdr(const Destination &d)
{
	return d.platform == "youtube" || d.platform == "custom" || d.protocol() == "srt" || d.protocol() == "rist";
}

video_t *Broadcaster::sdrVideo()
{
	if (m_sdrVideo)
		return m_sdrVideo;
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return nullptr;
	ovi.output_format = VIDEO_FORMAT_NV12;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	m_sdrView = obs_view_create();
	for (uint32_t ch = 0; ch < MAX_CHANNELS; ++ch)
		if (obs_source_t *src = obs_get_output_source(ch)) {
			obs_view_set_source(m_sdrView, ch, src);
			obs_source_release(src);
		}
	m_sdrVideo = obs_view_add2(m_sdrView, &ovi);
	return m_sdrVideo;
}

obs_encoder_t *Broadcaster::sdrEncoderFor(const Destination &d)
{
	video_t *v = sdrVideo();
	if (!v)
		return nullptr;
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	const int h = d.maxHeight > 0 && int(ovi.output_height) > d.maxHeight ? d.maxHeight : int(ovi.output_height);
	obs_encoder_t *&e = m_sdrEnc[h];
	if (!e) {
		obs_data_t *s = videoSettings(m_avcId, h < int(ovi.output_height) ? scaledKbps(h, m_videoKbps) : m_videoKbps, false);
		const QString name = QString("StudioSpace vidéo direct SDR %1p").arg(h);
		e = obs_video_encoder_create(m_avcId.toUtf8().constData(), name.toUtf8().constData(), s, nullptr);
		obs_data_release(s);
		if (!e)
			return nullptr;
		if (h < int(ovi.output_height))
			obs_encoder_set_scaled_size(e, (uint32_t(ovi.output_width) * uint32_t(h) / ovi.output_height + 1) & ~1u,
						    uint32_t(h));
		obs_encoder_set_video(e, v);
	}
	return e;
}

obs_encoder_t *Broadcaster::encoderFor(const Destination &d)
{
	if (d.reframed())
		return formatEncoder(d.format);
	if (m_hdr && !takesHdr(d))
		if (obs_encoder_t *e = sdrEncoderFor(d))
			return e;
	obs_video_info ovi = {};
	if (d.maxHeight <= 0 || !obs_get_video_info(&ovi) || int(ovi.output_height) <= d.maxHeight)
		return m_venc;
	obs_encoder_t *&e = m_scaled[d.maxHeight];
	const uint32_t w = (uint32_t(ovi.output_width) * uint32_t(d.maxHeight) / ovi.output_height + 1) & ~1u;
	if (e && (obs_encoder_get_width(e) != w || obs_encoder_get_height(e) != uint32_t(d.maxHeight))) {
		if (obs_encoder_active(e))
			return e;
		obs_encoder_release(e);
		e = nullptr;
	}
	if (!e) {
		obs_data_t *s = videoSettings(m_videoEncoderId, scaledKbps(d.maxHeight, m_videoKbps), false);
		const QString name = QString("StudioSpace vidéo direct %1p").arg(d.maxHeight);
		e = obs_video_encoder_create(m_videoEncoderId.toUtf8().constData(), name.toUtf8().constData(), s, nullptr);
		obs_data_release(s);
		if (!e)
			return m_venc;
		obs_encoder_set_scaled_size(e, w, uint32_t(d.maxHeight));
		obs_encoder_set_video(e, obs_get_video());
	}
	return e;
}

void Broadcaster::ensureStreamEncoders()
{
	if (!m_venc) {
		obs_data_t *s = videoSettings(m_videoEncoderId, m_videoKbps, false);
		m_venc = obs_video_encoder_create(m_videoEncoderId.toUtf8().constData(), "StudioSpace vidéo direct", s,
						  nullptr);
		obs_data_release(s);
		obs_encoder_set_video(m_venc, obs_get_video());
	}
	if (!m_aenc) {
		obs_data_t *s = obs_data_create();
		obs_data_set_int(s, "bitrate", 160);
		m_aenc = obs_audio_encoder_create("ffmpeg_aac", "StudioSpace audio direct", s, 0, nullptr);
		obs_data_release(s);
		obs_encoder_set_audio(m_aenc, obs_get_audio());
	}
}

bool Broadcaster::ensureWhipEncoders()
{
	if (!m_whipVenc) {
		obs_data_t *s = videoSettings(m_avcId, m_videoKbps, false);
		// WebRTC players do not take B-frames.
		obs_data_set_string(s, "profile", "baseline");
		obs_data_set_int(s, "bf", 0);
		m_whipVenc = obs_video_encoder_create(m_avcId.toUtf8().constData(), "StudioSpace vidéo WebRTC", s, nullptr);
		obs_data_release(s);
		video_t *v = m_hdr ? sdrVideo() : obs_get_video();
		if (m_whipVenc && v)
			obs_encoder_set_video(m_whipVenc, v);
	}
	if (!m_opus) {
		obs_data_t *s = obs_data_create();
		obs_data_set_int(s, "bitrate", 160);
		m_opus = obs_audio_encoder_create("ffmpeg_opus", "StudioSpace audio WebRTC", s, 0, nullptr);
		obs_data_release(s);
		if (m_opus)
			obs_encoder_set_audio(m_opus, obs_get_audio());
	}
	return m_whipVenc && m_opus;
}

void Broadcaster::setVideoKbps(int kbps)
{
	m_videoKbps = kbps;
	for (obs_encoder_t *e : {m_venc, m_vvenc, m_whipVenc})
		if (e) {
			obs_data_t *s = videoSettings(QString::fromUtf8(obs_encoder_get_id(e)), e == m_vvenc ? qMin(kbps, 6000) : kbps, false);
			if (e == m_whipVenc) {
				obs_data_set_string(s, "profile", "baseline");
				obs_data_set_int(s, "bf", 0);
			}
			obs_encoder_update(e, s);
			obs_data_release(s);
		}
	for (obs_encoder_t *e : m_fmtEnc)
		if (e) {
			obs_data_t *s = videoSettings(m_avcId, qMin(kbps, 6000), false);
			obs_encoder_update(e, s);
			obs_data_release(s);
		}
	for (auto it = m_scaled.begin(); it != m_scaled.end(); ++it)
		if (it.value()) {
			obs_data_t *s = videoSettings(m_videoEncoderId, scaledKbps(it.key(), kbps), false);
			obs_encoder_update(it.value(), s);
			obs_data_release(s);
		}
}

void Broadcaster::releaseOutput(Destination &d)
{
	if (d.output) {
		signal_handler_t *sh = obs_output_get_signal_handler(d.output);
		for (const char *sig : {"start", "stop", "reconnect", "reconnect_success"})
			signal_handler_disconnect(sh, sig, &Broadcaster::onOutputSignal, this);
		if (obs_output_active(d.output))
			obs_output_force_stop(d.output);
		obs_output_release(d.output);
		d.output = nullptr;
	}
	obs_service_release(d.service);
	d.service = nullptr;
}

bool Broadcaster::startOne(Destination &d)
{
	if (!d.ready()) {
		d.status = d.enabled ? "Adresse ou clé manquante" : "Désactivée";
		return false;
	}
	releaseOutput(d);
	const QString proto = d.protocol();
	const char *outputId = proto == "whip" ? "whip_output"
			       : proto == "rtmp" ? "rtmp_output"
						 : "ffmpeg_mpegts_muxer"; // SRT and RIST
	if (!hasOutputType(outputId)) {
		d.status = proto == "whip" ? "Erreur : module WebRTC absent" : "Erreur : module de diffusion absent";
		return false;
	}
	obs_data_t *ss = obs_data_create();
	QString server = d.server.trimmed();
	if (proto == "whip") {
		obs_data_set_string(ss, "server", server.toUtf8().constData());
		obs_data_set_string(ss, "bearer_token", d.key.toUtf8().constData());
		d.service = obs_service_create("whip_custom", d.name.toUtf8().constData(), ss, nullptr);
	} else {
		// SRT: the key is the stream id, added to the address when it
		// does not carry one already.
		if (proto == "srt" && !d.key.isEmpty() && !server.contains("streamid="))
			server += QString(server.contains('?') ? "&" : "?") + "streamid=" + d.key;
		obs_data_set_string(ss, "server", server.toUtf8().constData());
		obs_data_set_string(ss, "key", proto == "rtmp" ? d.key.toUtf8().constData() : "");
		d.service = obs_service_create("rtmp_custom", d.name.toUtf8().constData(), ss, nullptr);
	}
	obs_data_release(ss);

	obs_data_t *os = obs_data_create();
	if (proto == "rtmp") {
		// Adaptive bitrate: the encoder lowers the bitrate when the network
		// is congested and goes back up when it clears.
		obs_data_set_bool(os, "dyn_bitrate", true);
		obs_data_set_bool(os, "new_socket_loop_enabled", true);
		// Small send buffer: images leave as soon as they are made.
		obs_data_set_bool(os, "low_latency_mode_enabled", fastLive());
	}
	d.output = obs_output_create(outputId, d.name.toUtf8().constData(), os, nullptr);
	obs_data_release(os);
	if (!d.output || !d.service) {
		d.status = "Erreur : module de diffusion absent";
		return false;
	}
	// Lives have no time limit: reconnect forever, every 3 s.
	obs_output_set_reconnect_settings(d.output, 0, 3);
	obs_output_set_service(d.output, d.service);
	obs_encoder_t *framed = d.reframed() ? formatEncoder(d.format) : nullptr;
	if (d.reframed() && !framed) {
		d.status = "Erreur : format " + d.format + " indisponible";
		return false;
	}
	if (proto == "whip") {
		if (!ensureWhipEncoders()) {
			d.status = "Erreur : encodeur WebRTC indisponible";
			return false;
		}
		obs_output_set_video_encoder(d.output, framed ? framed : m_whipVenc);
		obs_output_set_audio_encoder(d.output, m_opus, 0);
	} else {
		obs_output_set_video_encoder(d.output, encoderFor(d));
		obs_output_set_audio_encoder(d.output, m_aenc, 0);
	}
	signal_handler_t *sh = obs_output_get_signal_handler(d.output);
	for (const char *sig : {"start", "stop", "reconnect", "reconnect_success"})
		signal_handler_connect(sh, sig, &Broadcaster::onOutputSignal, this);
	d.status = "Connexion…";
	d.kbps = 0;
	d.dropped = 0;
	d.lastBytes = 0;
	if (obs_output_start(d.output)) {
		return true;
	} else {
		const char *e = obs_output_get_last_error(d.output);
		d.status = QString("Erreur : %1").arg(e ? QString::fromUtf8(e) : "connexion refusée");
	}
	return false;
}

bool Broadcaster::startStreaming(QString *error)
{
	if (m_streaming)
		return true;
	int ready = 0;
	for (const Destination &d : m_dest)
		if (d.ready())
			++ready;
	if (!ready) {
		if (error)
			*error = T("Ajoutez au moins une destination avec son adresse et sa clé.");
		return false;
	}
	ensureStreamEncoders();
	int started = 0;
	for (Destination &d : m_dest)
		if (startOne(d))
			++started;
	if (!started) {
		if (error)
			*error = T("Aucune destination n'a pu démarrer.");
		emit stateChanged();
		return false;
	}
	m_streaming = true;
	m_streamClock.start();
	m_stats->start(1000);
	startMoments();
	emit stateChanged();
	return true;
}

bool Broadcaster::setDestinationLive(int i, bool on, QString *error)
{
	if (i < 0 || i >= m_dest.size())
		return false;
	Destination &d = m_dest[i];
	d.enabled = on;
	if (!m_streaming) {
		d.status = on ? "Prêt" : "Désactivée";
		emit stateChanged();
		return true;
	}
	if (!on) {
		// This platform stops; the others go on.
		if (d.output && obs_output_active(d.output))
			obs_output_stop(d.output);
		d.status = "Coupée";
		d.kbps = 0;
		emit stateChanged();
		return true;
	}
	const bool ok = startOne(d);
	if (!ok && error)
		*error = d.status;
	emit stateChanged();
	return ok;
}

void Broadcaster::stopStreaming()
{
	if (!m_streaming)
		return;
	for (Destination &d : m_dest) {
		if (d.output && obs_output_active(d.output))
			obs_output_stop(d.output);
		d.status = d.enabled ? "Prêt" : "Désactivée";
		d.kbps = 0;
	}
	m_streaming = false;
	// Once the outputs have let go of them, the 1:1 and 4:5 pictures stop.
	QTimer::singleShot(4000, this, [this] {
		if (!m_streaming)
			releaseFormats();
	});
	if (!m_recording) {
		m_stats->stop();
		stopMoments();
	}
	emit stateChanged();
}

void Broadcaster::onOutputSignal(void *data, calldata_t *cd)
{
	auto *self = static_cast<Broadcaster *>(data);
	obs_output_t *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
	const long long code = calldata_int(cd, "code");
	// Which signal: libobs passes no name, so read the output's state instead.
	QMetaObject::invokeMethod(self, [self, out, code] {
		for (Destination &d : self->m_dest) {
			if (d.output != out)
				continue;
			if (obs_output_reconnecting(out))
				d.status = "Reconnexion…";
			else if (obs_output_active(out))
				d.status = "En direct";
			else if (self->m_streaming && code != OBS_OUTPUT_SUCCESS) {
				const char *e = obs_output_get_last_error(out);
				d.status = code == OBS_OUTPUT_INVALID_STREAM ? "Erreur : clé refusée"
					   : code == OBS_OUTPUT_BAD_PATH    ? "Erreur : adresse invalide"
					   : code == OBS_OUTPUT_CONNECT_FAILED ? "Erreur : connexion impossible"
					   : QString("Erreur : %1").arg(e ? QString::fromUtf8(e) : QString::number(code));
			}
		}
		emit self->stateChanged();
	}, Qt::QueuedConnection);
}

void Broadcaster::pollStats()
{
	for (Destination &d : m_dest) {
		if (!d.output || !obs_output_active(d.output))
			continue;
		const uint64_t bytes = obs_output_get_total_bytes(d.output);
		d.kbps = bytes >= d.lastBytes ? double(bytes - d.lastBytes) * 8.0 / 1000.0 : 0;
		d.lastBytes = bytes;
		d.dropped = obs_output_get_frames_dropped(d.output);
		if (!obs_output_reconnecting(d.output))
			d.status = "En direct";
	}
	emit statsChanged();
}

bool Broadcaster::startRecording(QString *error)
{
	if (m_recording)
		return true;
	QDir().mkpath(m_recordFolder);
	if (!m_recVenc) {
		// Recording keeps a quality higher than the stream: it is the master for editing.
		obs_data_t *s = videoSettings(m_videoEncoderId, std::max(m_videoKbps * 2, 16000), true);
		m_recVenc = obs_video_encoder_create(m_videoEncoderId.toUtf8().constData(), "StudioSpace vidéo enregistrement",
						     s, nullptr);
		obs_data_release(s);
		obs_encoder_set_video(m_recVenc, obs_get_video());
		obs_data_t *a = obs_data_create();
		obs_data_set_int(a, "bitrate", 320);
		m_recAenc = obs_audio_encoder_create("ffmpeg_aac", "StudioSpace audio enregistrement", a, 0, nullptr);
		obs_data_release(a);
		obs_encoder_set_audio(m_recAenc, obs_get_audio());
	}
	m_lastRecording = QString("%1/StudioSpace %2.mkv")
				  .arg(m_recordFolder, QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss"));
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "path", m_lastRecording.toUtf8().constData());
	obs_output_release(m_recOutput);
	// MKV survives a power cut: the file stays readable up to the last second.
	m_recOutput = obs_output_create("ffmpeg_muxer", "StudioSpace enregistrement", s, nullptr);
	obs_data_release(s);
	if (!m_recOutput) {
		if (error)
			*error = T("Module d'enregistrement absent.");
		return false;
	}
	obs_output_set_video_encoder(m_recOutput, m_recVenc);
	obs_output_set_audio_encoder(m_recOutput, m_recAenc, 0);
	// Separate tracks follow the mix, in order (the file has no gaps).
	size_t slot = 1;
	for (int k = 1; k < 6; ++k) {
		if (!(m_recordTracks & (1u << k)))
			continue;
		if (!m_trackAenc[k]) {
			obs_data_t *a = obs_data_create();
			obs_data_set_int(a, "bitrate", 320);
			m_trackAenc[k] = obs_audio_encoder_create("ffmpeg_aac",
								  QString("StudioSpace piste %1").arg(k + 1).toUtf8().constData(),
								  a, size_t(k), nullptr);
			obs_data_release(a);
			obs_encoder_set_audio(m_trackAenc[k], obs_get_audio());
		}
		obs_output_set_audio_encoder(m_recOutput, m_trackAenc[k], slot++);
	}
	if (!obs_output_start(m_recOutput)) {
		if (error) {
			const char *e = obs_output_get_last_error(m_recOutput);
			*error = e ? QString::fromUtf8(e) : T("L'enregistrement n'a pas démarré.");
		}
		return false;
	}
	// The clock of the recording starts with the file (markers, programme log).
	m_recordClock.start();
	if (m_recordVertical && ensureVertical(nullptr)) {
		if (!m_recVVenc) {
			obs_data_t *vs = videoSettings(m_avcId, std::max(m_videoKbps * 2, 16000), true);
			m_recVVenc = obs_video_encoder_create(m_avcId.toUtf8().constData(),
							      "StudioSpace vidéo verticale enregistrement", vs, nullptr);
			obs_data_release(vs);
			obs_encoder_set_video(m_recVVenc, m_vertical->video());
		}
		QString vpath = m_lastRecording;
		vpath.replace(".mkv", " vertical.mkv");
		obs_data_t *vo = obs_data_create();
		obs_data_set_string(vo, "path", vpath.toUtf8().constData());
		obs_output_release(m_recVOutput);
		m_recVOutput = obs_output_create("ffmpeg_muxer", "StudioSpace enregistrement vertical", vo, nullptr);
		obs_data_release(vo);
		if (m_recVOutput) {
			obs_output_set_video_encoder(m_recVOutput, m_recVVenc);
			obs_output_set_audio_encoder(m_recVOutput, m_recAenc, 0);
			obs_output_start(m_recVOutput);
		}
	}
	m_recording = true;
	m_stats->start(1000);
	startMoments();
	emit stateChanged();
	return true;
}

obs_encoder_t *Broadcaster::createRecordVideoEncoder(const QString &name, video_t *video, int kbps) const
{
	obs_data_t *s = videoSettings(m_avcId, kbps, true);
	obs_data_set_string(s, "profile", "high");
	obs_encoder_t *e = obs_video_encoder_create(m_avcId.toUtf8().constData(), name.toUtf8().constData(), s, nullptr);
	obs_data_release(s);
	if (e)
		obs_encoder_set_video(e, video);
	return e;
}

void Broadcaster::stopRecording()
{
	if (!m_recording)
		return;
	obs_output_stop(m_recOutput);
	if (m_recVOutput && obs_output_active(m_recVOutput))
		obs_output_stop(m_recVOutput);
	m_recording = false;
	if (!m_streaming) {
		m_stats->stop();
		stopMoments();
	}
	emit stateChanged();
}

bool Broadcaster::save(const QString &path) const
{
	obs_data_t *root = obs_data_create();
	obs_data_array_t *arr = obs_data_array_create();
	for (const Destination &d : m_dest) {
		obs_data_t *o = obs_data_create();
		obs_data_set_string(o, "platform", d.platform.toUtf8().constData());
		obs_data_set_string(o, "name", d.name.toUtf8().constData());
		obs_data_set_string(o, "server", d.server.toUtf8().constData());
		obs_data_set_string(o, "key", d.key.toUtf8().constData());
		obs_data_set_bool(o, "enabled", d.enabled);
		obs_data_set_string(o, "format", d.format.toUtf8().constData());
		obs_data_set_int(o, "max_height", d.maxHeight);
		obs_data_array_push_back(arr, o);
		obs_data_release(o);
	}
	obs_data_set_array(root, "destinations", arr);
	obs_data_array_release(arr);
	obs_data_set_int(root, "video_kbps", m_videoKbps);
	obs_data_set_string(root, "record_folder", m_recordFolder.toUtf8().constData());
	obs_data_set_bool(root, "record_vertical", m_recordVertical);
	obs_data_set_int(root, "moments_sec", m_momentSec);
	obs_data_set_int(root, "moments_apres", m_momentAfter);
	QDir().mkpath(QFileInfo(path).absolutePath());
	const bool ok = obs_data_save_json_safe(root, path.toUtf8().constData(), "tmp", "bak");
	obs_data_release(root);
	return ok;
}

bool Broadcaster::load(const QString &path)
{
	obs_data_t *root = obs_data_create_from_json_file_safe(path.toUtf8().constData(), "bak");
	if (!root)
		return false;
	obs_data_array_t *arr = obs_data_get_array(root, "destinations");
	for (size_t i = 0; i < obs_data_array_count(arr); ++i) {
		obs_data_t *o = obs_data_array_item(arr, i);
		Destination d;
		d.platform = QString::fromUtf8(obs_data_get_string(o, "platform"));
		d.name = QString::fromUtf8(obs_data_get_string(o, "name"));
		d.server = QString::fromUtf8(obs_data_get_string(o, "server"));
		d.key = QString::fromUtf8(obs_data_get_string(o, "key"));
		d.enabled = obs_data_get_bool(o, "enabled");
		d.format = QString::fromUtf8(obs_data_get_string(o, "format"));
		if (!formats().contains(d.format)) // files from before the 1:1 and 4:5 formats
			d.format = obs_data_get_bool(o, "vertical") ? "9:16" : "16:9";
		d.maxHeight = obs_data_has_user_value(o, "max_height") ? int(obs_data_get_int(o, "max_height"))
										: defaultMaxHeight(d.platform);
		d.status = d.enabled ? "Prêt" : "Désactivée";
		m_dest.push_back(d);
		obs_data_release(o);
	}
	obs_data_array_release(arr);
	m_recordVertical = obs_data_get_bool(root, "record_vertical");
	if (const int ms = int(obs_data_get_int(root, "moments_sec")))
		m_momentSec = ms;
	m_momentAfter = std::clamp(int(obs_data_get_int(root, "moments_apres")), 0, 30);
	if (const int k = int(obs_data_get_int(root, "video_kbps")))
		m_videoKbps = k;
	const QString folder = QString::fromUtf8(obs_data_get_string(root, "record_folder"));
	if (!folder.isEmpty())
		m_recordFolder = folder;
	obs_data_release(root);
	emit stateChanged();
	return true;
}

QString Broadcaster::momentsFolder() const
{
	return m_recordFolder + "/" + T("Moments forts");
}

static obs_output_t *createReplay(const char *name, const QString &folder, const char *format, int seconds,
				  obs_encoder_t *venc, obs_encoder_t *aenc)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "directory", folder.toUtf8().constData());
	obs_data_set_string(s, "format", format);
	obs_data_set_string(s, "extension", "mp4"); // what phones and social apps read
	obs_data_set_bool(s, "allow_spaces", true);
	obs_data_set_int(s, "max_time_sec", seconds);
	obs_data_set_int(s, "max_size_mb", 2048);
	obs_output_t *o = obs_output_create("replay_buffer", name, s, nullptr);
	obs_data_release(s);
	if (!o)
		return nullptr;
	obs_output_set_video_encoder(o, venc);
	obs_output_set_audio_encoder(o, aenc, 0);
	if (!obs_output_start(o)) {
		obs_output_release(o);
		return nullptr;
	}
	return o;
}

void Broadcaster::startMoments()
{
	if (m_replay)
		return;
	// Share the encoders already running: the clips cost no extra computer power.
	obs_encoder_t *venc = m_recVenc ? m_recVenc : m_venc;
	obs_encoder_t *aenc = m_recVenc ? m_recAenc : m_aenc;
	if (!venc || !aenc)
		return;
	if (m_vertical && m_vertical->enabled() && m_vertical->video() && !m_recVVenc && !m_vvenc) {
		// Vertical picture on but nothing encodes it yet: clips need it.
		obs_data_t *vs = videoSettings(m_avcId, std::max(m_videoKbps * 2, 16000), true);
		m_recVVenc = obs_video_encoder_create(m_avcId.toUtf8().constData(),
						      "StudioSpace vidéo verticale enregistrement", vs, nullptr);
		obs_data_release(vs);
		obs_encoder_set_video(m_recVVenc, m_vertical->video());
	}
	obs_encoder_t *vvenc = m_recVVenc ? m_recVVenc : m_vvenc;
	const QString folder = momentsFolder();
	QDir().mkpath(folder);
	m_replay = createReplay("StudioSpace moments forts", folder, "Moment fort %CCYY-%MM-%DD %hh-%mm-%ss",
				m_momentSec + m_momentAfter, venc, aenc);
	if (m_replay)
		signal_handler_connect(obs_output_get_signal_handler(m_replay), "saved", &Broadcaster::onReplaySaved, this);
	if (m_replay && vvenc && m_vertical && m_vertical->enabled()) {
		m_replayV = createReplay("StudioSpace moments forts vertical", folder,
					 "Moment fort %CCYY-%MM-%DD %hh-%mm-%ss vertical", m_momentSec + m_momentAfter,
					 vvenc, aenc);
		if (m_replayV)
			signal_handler_connect(obs_output_get_signal_handler(m_replayV), "saved",
					       &Broadcaster::onReplaySavedV, this);
	}
}

void Broadcaster::stopMoments()
{
	for (obs_output_t **o : {&m_replay, &m_replayV}) {
		if (!*o)
			continue;
		signal_handler_disconnect(obs_output_get_signal_handler(*o), "saved",
					  o == &m_replay ? &Broadcaster::onReplaySaved : &Broadcaster::onReplaySavedV, this);
		if (obs_output_active(*o))
			obs_output_stop(*o);
		obs_output_release(*o);
		*o = nullptr;
	}
}

bool Broadcaster::saveMoment()
{
	if (!momentsReady())
		return false;
	for (obs_output_t *o : {m_replay, m_replayV}) {
		if (!o || !obs_output_active(o))
			continue;
		calldata_t cd = {};
		proc_handler_call(obs_output_get_proc_handler(o), "save", &cd);
		calldata_free(&cd);
	}
	return true;
}

// The "saved" signal carries no data: one callback per picture.
void Broadcaster::onReplaySaved(void *data, calldata_t *)
{
	auto *self = static_cast<Broadcaster *>(data);
	self->emitMomentFile(self->m_replay, false);
}

void Broadcaster::onReplaySavedV(void *data, calldata_t *)
{
	auto *self = static_cast<Broadcaster *>(data);
	self->emitMomentFile(self->m_replayV, true);
}

void Broadcaster::emitMomentFile(obs_output_t *out, bool vertical)
{
	auto *self = this;
	if (!out)
		return;
	calldata_t r = {};
	proc_handler_call(obs_output_get_proc_handler(out), "get_last_replay", &r);
	const QString path = QString::fromUtf8(calldata_string(&r, "path"));
	calldata_free(&r);
	QMetaObject::invokeMethod(self, [self, path, vertical] { emit self->momentFileSaved(path, vertical); },
				  Qt::QueuedConnection);
}

int Broadcaster::sendCaption(const QString &text, double seconds)
{
	if (!m_streaming || text.trimmed().isEmpty())
		return 0;
	// 608 captions hold 32 characters a row: keep the end of long sentences.
	QString t = text.simplified();
	if (t.size() > 96)
		t = "…" + t.right(95);
	const QByteArray utf8 = t.toUtf8();
	int n = 0;
	for (const Destination &d : std::as_const(m_dest))
		if (d.output && obs_output_active(d.output)) {
			obs_output_output_caption_text2(d.output, utf8.constData(), seconds);
			++n;
		}
	return n;
}
