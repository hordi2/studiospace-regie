#include "camformat.h"
#include "guests.h"
#include "ui/i18n.h"
#include <QByteArray>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace camformat {

namespace {
// Test without a camera (STUDIOSPACE_FORMATS_TEST=1): a source named "iPhone…"
// acts as an iPhone in Continuity Camera, one named "Webcam…" as a 4K USB-C
// webcam, both with the format lists their Mac module gives.
QStringList fakeFormats(obs_source_t *src)
{
	if (!src || qEnvironmentVariableIntValue("STUDIOSPACE_FORMATS_TEST") != 1)
		return {};
	const QString name = QString::fromUtf8(obs_source_get_name(src));
	QStringList raw;
	if (name.startsWith("iPhone"))
		raw = {"1920x1440 1.000-30.000 1 875704438", "1920x1080 1.000-30.000 1 875704438",
		       "1920x1080 1.000-30.000 1 875704422", "1280x720 1.000-60.000 1 875704438",
		       "640x480 1.000-30.000 1 875704438"};
	else if (name.startsWith("Webcam"))
		raw = {"3840x2160 5.000-30.000 1 875704438", "2560x1440 5.000-30.000 1 875704438",
		       "1920x1080 5.000-30.00030.000-60.000 1 875704438", "1280x720 5.000-60.000 1 875704438",
		       "640x480 5.000-30.000 1 875704438"};
	QStringList out;
	for (const QString &r : raw)
		out << QString::fromLatin1(r.toUtf8().toBase64());
	return out;
}

QString idOf(obs_source_t *src)
{
	if (!fakeFormats(src).isEmpty())
		return "macos-avcapture";
	const char *id = src ? obs_source_get_unversioned_id(src) : nullptr;
	return id ? QString::fromUtf8(id) : QString();
}

bool isMac(const QString &id)
{
	return id == "macos-avcapture" || id == "macos-avcapture-fast" || id == "av_capture_input";
}

// The régie's own copy of the settings, so probing never touches the camera.
obs_data_t *copySettings(obs_source_t *src)
{
	obs_data_t *cur = obs_source_get_settings(src);
	obs_data_t *d = obs_data_create();
	obs_data_apply(d, cur);
	obs_data_release(cur);
	return d;
}

bool same(double a, double b)
{
	return std::fabs(a - b) < 0.02;
}

void sortRates(QVector<Rate> &r)
{
	std::sort(r.begin(), r.end(), [](const Rate &a, const Rate &b) { return a.fps > b.fps; });
}

// Phone: what the page said its camera can do.
bool phoneCaps(obs_source_t *src, GuestHub::Info &out)
{
	GuestHub *hub = GuestHub::instance();
	if (!hub)
		return false;
	obs_data_t *s = obs_source_get_settings(src);
	const QString room = QString::fromUtf8(obs_data_get_string(s, "room"));
	obs_data_release(s);
	for (const GuestHub::Info &g : hub->guests())
		if (g.room == room) {
			out = g;
			return g.capHeight > 0;
		}
	return false;
}

QVector<Mode> phoneModes(int maxLong, int maxShort, double maxFps)
{
	struct Size {
		int w, h;
	};
	const Size sizes[] = {{3840, 2160}, {2560, 1440}, {1920, 1080}, {1280, 720}};
	QVector<Mode> out;
	for (const Size &s : sizes) {
		if (s.w > maxLong || s.h > maxShort)
			continue;
		Mode m{s.w, s.h, {}, {}};
		for (double f : {60.0, 50.0, 30.0, 25.0, 24.0})
			if (f <= maxFps + 0.5)
				m.rates << Rate{f, uint32_t(f), 1, QString::number(f)};
		if (m.rates.isEmpty())
			m.rates << Rate{30, 30, 1, "30"};
		out << m;
	}
	return out;
}
} // namespace

Kind kindOf(obs_source_t *src)
{
	const QString id = idOf(src);
	if (isMac(id) || id == "dshow_input" || id == "v4l2_input")
		return Kind::Cable;
	if (id == guests::kVideoId) {
		obs_data_t *s = obs_source_get_settings(src);
		const bool phone = QString::fromUtf8(obs_data_get_string(s, "mode")) == "camera";
		obs_data_release(s);
		return phone ? Kind::Phone : Kind::Fixed;
	}
	if (id == "decklink-input" || id == "studiospace_ndi")
		return Kind::Fixed;
	if (id == "ffmpeg_source") {
		obs_data_t *s = obs_source_get_settings(src);
		const bool live = !obs_data_get_bool(s, "is_local_file");
		obs_data_release(s);
		return live ? Kind::Fixed : Kind::None;
	}
	return Kind::None;
}

bool isCamera(obs_source_t *src)
{
	return kindOf(src) != Kind::None;
}

bool parseMacFormat(const QString &token, int &w, int &h, QVector<QPair<double, double>> &ranges)
{
	const QString text = QString::fromUtf8(QByteArray::fromBase64(token.toLatin1()));
	static const QRegularExpression size("^(\\d+)x(\\d+) ");
	const auto m = size.match(text);
	if (!m.hasMatch())
		return false;
	w = m.captured(1).toInt();
	h = m.captured(2).toInt();
	// Ranges are written one after the other, "%.3f-%.3f" each, no separator.
	static const QRegularExpression range("(\\d+\\.\\d{3})-(\\d+\\.\\d{3})");
	ranges.clear();
	auto it = range.globalMatch(text.mid(m.capturedLength()));
	while (it.hasNext()) {
		const auto r = it.next();
		ranges << qMakePair(r.captured(1).toDouble(), r.captured(2).toDouble());
	}
	return w > 0 && h > 0;
}

QVector<Rate> ratesInRanges(const QVector<QPair<double, double>> &ranges)
{
	struct Std {
		double fps;
		uint32_t num, den;
	};
	// The rates people choose (NTSC 29,97 / 59,94 are left out: the module
	// films 30 / 60 with the same sensor mode).
	const Std list[] = {{240, 240, 1}, {120, 120, 1}, {100, 100, 1}, {60, 60, 1},
			    {50, 50, 1},   {30, 30, 1},   {25, 25, 1},   {24, 24, 1}};
	QVector<Rate> out;
	for (const Std &s : list) {
		bool inside = false;
		for (const auto &r : ranges)
			inside = inside || (s.fps >= r.first - 0.01 && s.fps <= r.second + 0.01);
		if (inside)
			out << Rate{s.fps, s.num, s.den, {}};
	}
	// A camera whose only rate is unusual (15, 20…): keep its highest.
	if (out.isEmpty())
		for (const auto &r : ranges)
			if (r.second >= 1) {
				const uint32_t n = uint32_t(std::lround(r.second));
				out << Rate{double(n), n, 1, {}};
			}
	sortRates(out);
	return out;
}

QVector<Mode> merge(QVector<Mode> list)
{
	QVector<Mode> out;
	for (const Mode &m : list) {
		auto it = std::find_if(out.begin(), out.end(),
				       [&](const Mode &o) { return o.width == m.width && o.height == m.height; });
		if (it == out.end()) {
			out << m;
			continue;
		}
		// Same size, another pixel format: add only the rates not there yet
		// (the first format listed, the module's favourite, wins).
		for (const Rate &r : m.rates) {
			bool known = false;
			for (const Rate &o : it->rates)
				known = known || same(o.fps, r.fps);
			if (!known)
				it->rates << r;
		}
		sortRates(it->rates);
	}
	std::stable_sort(out.begin(), out.end(), [](const Mode &a, const Mode &b) {
		return qint64(a.width) * a.height > qint64(b.width) * b.height;
	});
	// Very small sizes are of no use in a régie.
	out.erase(std::remove_if(out.begin(), out.end(), [](const Mode &m) { return m.height < 360; }), out.end());
	return out;
}

static QVector<Mode> macModes(obs_source_t *src)
{
	QVector<Mode> list;
	const QStringList fake = fakeFormats(src);
	if (!fake.isEmpty()) {
		for (const QString &token : fake) {
			Mode m;
			QVector<QPair<double, double>> ranges;
			if (!parseMacFormat(token, m.width, m.height, ranges))
				continue;
			m.rates = ratesInRanges(ranges);
			for (Rate &r : m.rates)
				r.token = token;
			list << m;
		}
		return merge(list);
	}
	obs_properties_t *props = obs_source_properties(src);
	if (!props)
		return list;
	obs_data_t *d = copySettings(src);
	obs_data_set_bool(d, "use_preset", false);
	obs_properties_apply_settings(props, d); // fills the device's formats
	obs_property_t *p = obs_properties_get(props, "supported_format");
	const size_t n = p ? obs_property_list_item_count(p) : 0;
	for (size_t i = 0; i < n; ++i) {
		const QString token = QString::fromUtf8(obs_property_list_item_string(p, i));
		Mode m;
		QVector<QPair<double, double>> ranges;
		if (!parseMacFormat(token, m.width, m.height, ranges))
			continue;
		m.rates = ratesInRanges(ranges);
		for (Rate &r : m.rates)
			r.token = token;
		if (!m.rates.isEmpty())
			list << m;
	}
	obs_data_release(d);
	obs_properties_destroy(props);
	return merge(list);
}

static QVector<Mode> dshowModes(obs_source_t *src)
{
	QVector<Mode> list;
	obs_properties_t *props = obs_source_properties(src);
	if (!props)
		return list;
	obs_data_t *d = copySettings(src);
	obs_data_set_int(d, "res_type", 1);	// custom
	obs_data_set_int(d, "video_format", 0); // any
	obs_properties_apply_settings(props, d);
	obs_property_t *res = obs_properties_get(props, "resolution");
	obs_property_t *fps = obs_properties_get(props, "frame_interval");
	QStringList sizes;
	for (size_t i = 0; res && i < obs_property_list_item_count(res); ++i)
		sizes << QString::fromUtf8(obs_property_list_item_string(res, i));
	for (const QString &s : sizes) {
		const QStringList wh = s.split('x');
		if (wh.size() != 2)
			continue;
		Mode m{wh[0].toInt(), wh[1].toInt(), {}, s};
		obs_data_set_string(d, "resolution", s.toUtf8().constData());
		obs_data_set_int(d, "frame_interval", -1);
		obs_property_modified(res, d); // refills the rates for this size
		for (size_t i = 0; fps && i < obs_property_list_item_count(fps); ++i) {
			const long long interval = obs_property_list_item_int(fps, i);
			if (interval <= 0 || obs_property_list_item_disabled(fps, i))
				continue;
			const double f = 10000000.0 / double(interval);
			// Whole rates only (60, 30…); NTSC 59,94 / 29,97 film the same.
			if (!same(f, std::round(f)) || f < 10)
				continue;
			m.rates << Rate{std::round(f), uint32_t(std::lround(f)), 1, QString::number(interval)};
		}
		sortRates(m.rates);
		if (m.width > 0 && m.height > 0 && !m.rates.isEmpty())
			list << m;
	}
	obs_data_release(d);
	obs_properties_destroy(props);
	return merge(list);
}

static QVector<Mode> v4l2Modes(obs_source_t *src)
{
	QVector<Mode> list;
	obs_properties_t *props = obs_source_properties(src);
	if (!props)
		return list;
	obs_data_t *d = copySettings(src);
	obs_properties_apply_settings(props, d);
	obs_property_t *res = obs_properties_get(props, "resolution");
	obs_property_t *fr = obs_properties_get(props, "framerate");
	QVector<long long> sizes;
	for (size_t i = 0; res && i < obs_property_list_item_count(res); ++i)
		if (obs_property_list_item_int(res, i) > 0)
			sizes << obs_property_list_item_int(res, i);
	for (long long packed : sizes) {
		Mode m{int(packed >> 16), int(packed & 0xffff), {}, QString::number(packed)};
		obs_data_set_int(d, "resolution", packed);
		obs_property_modified(res, d);
		for (size_t i = 0; fr && i < obs_property_list_item_count(fr); ++i) {
			const long long v = obs_property_list_item_int(fr, i);
			const uint32_t num = uint32_t(v >> 16), den = uint32_t(v & 0xffff);
			if (v <= 0 || num == 0)
				continue;
			// v4l2 gives the frame interval: num/den seconds.
			m.rates << Rate{double(den) / num, den, num, QString::number(v)};
		}
		sortRates(m.rates);
		if (!m.rates.isEmpty())
			list << m;
	}
	obs_data_release(d);
	obs_properties_destroy(props);
	return merge(list);
}

QVector<Mode> phoneDefaults()
{
	return phoneModes(3840, 2160, 60);
}

QVector<Mode> modes(obs_source_t *src)
{
	const QString id = idOf(src);
	if (isMac(id))
		return macModes(src);
	if (id == "dshow_input")
		return dshowModes(src);
	if (id == "v4l2_input")
		return v4l2Modes(src);
	if (kindOf(src) == Kind::Phone) {
		GuestHub::Info g;
		if (!phoneCaps(src, g))
			return {};
		return phoneModes(std::max(g.capWidth, g.capHeight), std::min(g.capWidth, g.capHeight), g.capFps);
	}
	return {};
}

Choice chosen(obs_source_t *src)
{
	Choice c;
	obs_data_t *s = obs_source_get_settings(src);
	const QString id = idOf(src);
	if (isMac(id)) {
		c.automatic = obs_data_get_bool(s, "use_preset");
		QVector<QPair<double, double>> ranges;
		parseMacFormat(QString::fromUtf8(obs_data_get_string(s, "supported_format")), c.width, c.height, ranges);
		media_frames_per_second f{};
		if (obs_data_get_frames_per_second(s, "frame_rate", &f, nullptr) && f.denominator)
			c.fps = double(f.numerator) / f.denominator;
	} else if (id == "dshow_input") {
		c.automatic = obs_data_get_int(s, "res_type") != 1;
		const QStringList wh = QString::fromUtf8(obs_data_get_string(s, "resolution")).split('x');
		if (wh.size() == 2) {
			c.width = wh[0].toInt();
			c.height = wh[1].toInt();
		}
		const long long iv = obs_data_get_int(s, "frame_interval");
		if (iv > 0)
			c.fps = 10000000.0 / double(iv);
	} else if (id == "v4l2_input") {
		const long long r = obs_data_get_int(s, "resolution"), f = obs_data_get_int(s, "framerate");
		c.automatic = r <= 0;
		if (r > 0) {
			c.width = int(r >> 16);
			c.height = int(r & 0xffff);
		}
		if (f > 0 && (f >> 16))
			c.fps = double(f & 0xffff) / double(f >> 16);
	} else if (kindOf(src) == Kind::Phone) {
		c.height = int(obs_data_get_int(s, "want_height"));
		c.fps = obs_data_get_double(s, "want_fps");
		c.width = c.height * 16 / 9;
		c.automatic = c.height <= 0;
	}
	obs_data_release(s);
	return c;
}

bool apply(obs_source_t *src, int width, int height, double fps)
{
	const QVector<Mode> list = modes(src);
	const Kind kind = kindOf(src);
	const Mode *mode = nullptr;
	for (const Mode &m : list)
		if (m.width == width && m.height == height)
			mode = &m;
	if (kind == Kind::Phone && list.isEmpty()) {
		// Not connected yet: the phone checks the format when it arrives.
		for (const Mode &m : phoneDefaults())
			if (m.width == width && m.height == height)
				mode = &m;
	}
	if (!mode || mode->rates.isEmpty())
		return false;
	const Rate *rate = &mode->rates.first();
	if (fps > 0)
		for (const Rate &r : mode->rates)
			if (same(r.fps, fps))
				rate = &r;
	const QString id = idOf(src);
	obs_data_t *d = obs_data_create();
	if (isMac(id)) {
		obs_data_set_bool(d, "use_preset", false);
		obs_data_set_string(d, "supported_format", rate->token.toUtf8().constData());
		media_frames_per_second f{rate->num, rate->den};
		obs_data_set_frames_per_second(d, "frame_rate", f, nullptr);
	} else if (id == "dshow_input") {
		obs_data_set_int(d, "res_type", 1);
		obs_data_set_string(d, "resolution", mode->token.toUtf8().constData());
		obs_data_set_string(d, "last_resolution", mode->token.toUtf8().constData());
		obs_data_set_int(d, "frame_interval", rate->token.toLongLong());
		obs_data_set_int(d, "video_format", 0);
	} else if (id == "v4l2_input") {
		obs_data_set_int(d, "resolution", mode->token.toLongLong());
		obs_data_set_int(d, "framerate", rate->token.toLongLong());
	} else if (kind == Kind::Phone) {
		obs_data_set_int(d, "want_height", height);
		obs_data_set_double(d, "want_fps", rate->fps);
	} else {
		obs_data_release(d);
		return false;
	}
	obs_data_set_bool(d, "ss_format", true); // chosen by the régie or the user
	obs_source_update(src, d);
	obs_data_release(d);
	if (kind == Kind::Phone && GuestHub::instance()) {
		obs_data_t *s = obs_source_get_settings(src);
		GuestHub::instance()->requestFormat(QString::fromUtf8(obs_data_get_string(s, "room")), height, rate->fps);
		obs_data_release(s);
	}
	return true;
}

bool applyBest(obs_source_t *src)
{
	const Kind kind = kindOf(src);
	if (kind == Kind::Fixed || kind == Kind::None)
		return false;
	QVector<Mode> list = modes(src);
	if (list.isEmpty())
		list = kind == Kind::Phone ? phoneDefaults() : list;
	if (list.isEmpty())
		return false;
	// 1080p when the device has it; otherwise the biggest 16:9 size up to
	// 1080p, then the biggest size of all. 30 images per second when offered
	// (the usual rate of a live, lighter for the computer), else the highest.
	const Mode *pick = nullptr;
	for (const Mode &m : list)
		if (m.width == 1920 && m.height == 1080)
			pick = &m;
	for (const Mode &m : list)
		if (!pick && m.height <= 1080 && std::abs(m.width * 9 - m.height * 16) <= 16)
			pick = &m;
	if (!pick)
		pick = &list.first();
	double fps = pick->rates.isEmpty() ? 0 : pick->rates.first().fps;
	for (const Rate &r : pick->rates)
		if (same(r.fps, 30))
			fps = r.fps;
	return apply(src, pick->width, pick->height, fps);
}

void applyAutomatic(obs_source_t *src)
{
	const QString id = idOf(src);
	obs_data_t *d = obs_data_create();
	if (isMac(id))
		obs_data_set_bool(d, "use_preset", true);
	else if (id == "dshow_input")
		obs_data_set_int(d, "res_type", 0);
	else if (id == "v4l2_input") {
		obs_data_set_int(d, "resolution", -1);
		obs_data_set_int(d, "framerate", -1);
	} else if (kindOf(src) == Kind::Phone) {
		obs_data_set_int(d, "want_height", 0);
		obs_data_set_double(d, "want_fps", 0);
	}
	obs_data_set_bool(d, "ss_format", true);
	obs_source_update(src, d);
	obs_data_release(d);
	if (kindOf(src) == Kind::Phone && GuestHub::instance()) {
		obs_data_t *s = obs_source_get_settings(src);
		GuestHub::instance()->requestFormat(QString::fromUtf8(obs_data_get_string(s, "room")), 1080, 30);
		obs_data_release(s);
	}
}

void upgradeOldCameras()
{
	obs_enum_sources(
		[](void *, obs_source_t *src) {
			if (kindOf(src) != Kind::Cable && kindOf(src) != Kind::Phone)
				return true;
			obs_data_t *s = obs_source_get_settings(src);
			const bool done = obs_data_get_bool(s, "ss_format");
			obs_data_release(s);
			if (!done)
				applyBest(src);
			return true;
		},
		nullptr);
}

QString label(int w, int h)
{
	const int shortSide = std::min(w, h), longSide = std::max(w, h);
	QString name;
	if (longSide >= 3840 && shortSide >= 2160)
		name = longSide >= 4096 ? "4K DCI" : "4K";
	else if (shortSide == 1440 && longSide == 2560)
		name = "1440p";
	else if (shortSide == 1080 && longSide == 1920)
		name = "1080p";
	else if (shortSide == 720 && longSide == 1280)
		name = "720p";
	else if (shortSide == 480 || shortSide == 576)
		name = T("SD");
	const QString size = QString("%1×%2").arg(w).arg(h);
	QString ratio;
	const double r = double(longSide) / std::max(1, shortSide);
	if (std::fabs(r - 4.0 / 3) < 0.02)
		ratio = " (4:3)";
	else if (std::fabs(r - 16.0 / 9) > 0.03)
		ratio = QString(" (%1:1)").arg(r, 0, 'f', 2);
	return name.isEmpty() ? size + ratio : name + " · " + size + ratio;
}

QString fpsLabel(double fps)
{
	if (same(fps, 60000.0 / 1001))
		return "59,94";
	if (same(fps, 30000.0 / 1001))
		return "29,97";
	if (same(fps, std::round(fps)))
		return QString::number(int(std::lround(fps)));
	return QString::number(fps, 'f', 2).replace('.', ',');
}

QString note(obs_source_t *src, const QVector<Mode> &list)
{
	const Kind kind = kindOf(src);
	const QString name = QString::fromUtf8(obs_source_get_name(src)).toLower();
	if (kind == Kind::Fixed) {
		const QString id = idOf(src);
		if (id == "decklink-input")
			return T("Une caméra SDI ou HDMI sur carte Blackmagic : la régie suit tout de suite le format que la caméra "
				 "envoie. La résolution et les images par seconde se règlent dans le menu de la caméra.");
		if (id == "studiospace_ndi")
			return T("Une caméra NDI envoie son propre format : réglez la résolution et les images par seconde dans "
				 "son menu ou son appli. La régie prend ce qui arrive, jusqu'en 4K.");
		if (id == guests::kVideoId)
			return T("Un invité à distance envoie jusqu'en 1080p selon sa connexion. Pour choisir la qualité, ajoutez "
				 "son téléphone comme « Caméra téléphone ».");
		return T("Cette source arrive par le réseau : la résolution et les images par seconde se règlent dans la "
			 "caméra, l'encodeur ou le logiciel qui envoie. La régie prend ce qui arrive.");
	}
	if (kind == Kind::Phone && list.isEmpty())
		return T("Le téléphone n'est pas encore connecté. Choisissez la qualité voulue : dès qu'il arrive, il dit ce que "
			 "sa caméra sait faire et la régie garde le meilleur possible.");
	if (list.isEmpty())
		return T("Cet appareil ne donne pas la liste de ses formats. La régie le laisse choisir lui-même.");
	const Mode &best = list.first();
	const double bestFps = best.rates.isEmpty() ? 0 : best.rates.first().fps;
	QString s = QString(T("Le plus grand format de cet appareil : %1, jusqu'à %2 images par seconde."))
			    .arg(label(best.width, best.height), fpsLabel(bestFps));
	// Higher rates in a smaller size (60 i/s in 720p…).
	for (const Mode &m : list)
		if (!m.rates.isEmpty() && m.rates.first().fps > bestFps + 1) {
			s += " " + QString(T("%1 i/s possible en %2.")).arg(fpsLabel(m.rates.first().fps), label(m.width, m.height));
			break;
		}
	const bool has4k = std::max(best.width, best.height) >= 3840;
	if (!has4k) {
		if (name.contains("iphone") || name.contains("ipad") || name.contains("continuit"))
			s += " " + T("La 4K n'est pas disponible : un iPhone en Caméra de continuité envoie au plus du 1080p "
				     "(ou 1920×1440 en 4:3). Pour la 4K, ajoutez l'iPhone comme « Caméra téléphone » par QR code.");
		else if (kind == Kind::Phone)
			s += " " + T("La 4K n'est pas disponible sur ce téléphone, ou pas dans son navigateur.");
		else
			s += " " + T("La 4K n'est pas disponible : cet appareil ne la propose pas. Une caméra branchée en HDMI "
				     "passe par un boîtier de capture, qui décide du format maximum.");
	}
	return s;
}

QString describe(const QVector<Mode> &list)
{
	QStringList lines;
	for (const Mode &m : list) {
		QStringList r;
		for (const Rate &x : m.rates)
			r << fpsLabel(x.fps);
		lines << label(m.width, m.height) + " : " + r.join(", ");
	}
	return lines.join('\n');
}
}
