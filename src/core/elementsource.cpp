#include "elementsource.h"
#include "ui/i18n.h"
#include "ui/qr.h"
#include <graphics/graphics.h>
#include <util/platform.h>
#include <QDateTime>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QTime>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstring>
#include <mutex>
#include <vector>

namespace element {

const QVector<Kind> &kinds()
{
	static const QVector<Kind> k = {
		{"horloge", T("Horloge"), "◷", T("L'heure en direct, avec ou sans les secondes, ou la date")},
		{"rebours", T("Compte à rebours"), "⏳", T("Jusqu'à une heure précise ou pendant un temps : « Le culte commence dans… »")},
		{"chrono", T("Chronomètre"), "⏱", T("Temps de parole, durée d'un jeu, d'une prière")},
		{"forme", T("Forme"), "◆", T("Rectangle, rond, triangle, ligne, flèche, étoile, avec bordure")},
		{"degrade", T("Dégradé"), "▤", T("Fond en dégradé de deux couleurs, dans le sens voulu")},
		{"qr", T("QR code"), "▦", T("Un lien à scanner : don, inscription, site, réseaux")},
		{"defilant", T("Texte défilant"), "⇢", T("Un bandeau qui défile : annonces, versets, dons")},
		{"visualiseur", T("Visualiseur audio"), "▮▯▮", T("Des barres qui bougent avec la voix ou la musique (podcast)")},
	};
	return k;
}

QString label(const QString &kind)
{
	for (const Kind &k : kinds())
		if (k.id == kind)
			return k.label;
	return T("Élément");
}

static void setColor(obs_data_t *d, const char *key, const QColor &c)
{
	obs_data_set_string(d, key, c.name(QColor::HexArgb).toUtf8().constData());
}

static QColor color(obs_data_t *d, const char *key)
{
	const char *s = obs_data_get_string(d, key);
	return s && *s ? QColor(QString::fromUtf8(s)) : QColor();
}

obs_data_t *defaults(const QString &kind)
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "kind", kind.toUtf8().constData());
	setColor(d, "color", Qt::white);
	setColor(d, "color2", QColor("#1A5BFF"));
	setColor(d, "bg", QColor(7, 11, 36, 200));
	obs_data_set_string(d, "font", "Sora");
	obs_data_set_bool(d, "bold", true);
	obs_data_set_int(d, "w", 640);
	obs_data_set_int(d, "h", 180);
	if (kind == "horloge") {
		obs_data_set_string(d, "format", "HH:mm");
	} else if (kind == "rebours") {
		obs_data_set_string(d, "target", "300");
		obs_data_set_string(d, "text", T("C'est parti !").toUtf8().constData());
		obs_data_set_string(d, "label", T("Début dans").toUtf8().constData());
		obs_data_set_int(d, "w", 760);
		obs_data_set_int(d, "h", 220);
	} else if (kind == "chrono") {
		obs_data_set_string(d, "label", "");
	} else if (kind == "forme") {
		obs_data_set_string(d, "shape", "arrondi");
		setColor(d, "color", QColor("#1A5BFF"));
		setColor(d, "color2", Qt::white);
		obs_data_set_string(d, "bg", "");
		obs_data_set_int(d, "radius", 40);
		obs_data_set_int(d, "border", 0);
		obs_data_set_int(d, "w", 600);
		obs_data_set_int(d, "h", 400);
	} else if (kind == "degrade") {
		setColor(d, "color", QColor("#1A5BFF"));
		setColor(d, "color2", QColor("#070B24"));
		obs_data_set_int(d, "angle", 135);
		obs_data_set_int(d, "w", 1920);
		obs_data_set_int(d, "h", 1080);
	} else if (kind == "qr") {
		obs_data_set_string(d, "url", "https://studiospace.me");
		obs_data_set_string(d, "label", T("Scannez-moi").toUtf8().constData());
		obs_data_set_int(d, "w", 420);
		obs_data_set_int(d, "h", 500);
	} else if (kind == "defilant") {
		obs_data_set_string(d, "text", T("Bienvenue sur StudioSpace  ·  Abonnez-vous  ·  Partagez le direct").toUtf8().constData());
		obs_data_set_string(d, "label", T("INFO").toUtf8().constData());
		obs_data_set_int(d, "speed", 140);
		obs_data_set_int(d, "w", 1920);
		obs_data_set_int(d, "h", 84);
	} else if (kind == "visualiseur") {
		obs_data_set_string(d, "style", "barres");
		obs_data_set_string(d, "audio", "");
		obs_data_set_string(d, "bg", "");
		setColor(d, "color", QColor("#7EA6FF"));
		setColor(d, "color2", QColor("#1A5BFF"));
		obs_data_set_int(d, "w", 900);
		obs_data_set_int(d, "h", 240);
	}
	return d;
}

// Drawing ----------------------------------------------------------------

static QFont fontOf(obs_data_t *d, double px)
{
	QString fam = QString::fromUtf8(obs_data_get_string(d, "font"));
	if (fam.isEmpty())
		fam = "Sora";
	QFont f(fam);
	f.setPixelSize(std::max(1, int(px)));
	f.setWeight(obs_data_get_bool(d, "bold") ? QFont::Bold : QFont::Normal);
	f.setItalic(obs_data_get_bool(d, "italic"));
	f.setHintingPreference(QFont::PreferNoHinting);
	return f;
}

static QString two(qint64 v) { return QString("%1").arg(v, 2, 10, QChar('0')); }

static QString hms(qint64 secs, bool forceHours = false)
{
	const bool neg = secs < 0;
	secs = std::llabs(secs);
	const qint64 h = secs / 3600, m = (secs / 60) % 60, s = secs % 60;
	QString out = (h || forceHours) ? QString("%1:%2:%3").arg(h).arg(two(m), two(s)) : QString("%1:%2").arg(two(m), two(s));
	return neg ? "-" + out : out;
}

// A text in a pill, the StudioSpace way, filling the picture.
static void pillText(QPainter &p, obs_data_t *d, const QSize &sz, const QString &big, const QString &small)
{
	const QRectF r(0, 0, sz.width(), sz.height());
	const QColor bg = color(d, "bg");
	if (bg.isValid() && bg.alpha() > 0) {
		p.setPen(Qt::NoPen);
		p.setBrush(bg);
		p.drawRoundedRect(r.adjusted(2, 2, -2, -2), r.height() * 0.28, r.height() * 0.28);
		// The blue ribbon of the charter on the left.
		const QColor accent = color(d, "color2");
		if (accent.isValid()) {
			p.setBrush(accent);
			QPainterPath clip;
			clip.addRoundedRect(r.adjusted(2, 2, -2, -2), r.height() * 0.28, r.height() * 0.28);
			p.save();
			p.setClipPath(clip);
			p.drawRect(QRectF(2, 2, r.height() * 0.09, r.height() - 4));
			p.restore();
		}
	}
	const QColor fg = color(d, "color").isValid() ? color(d, "color") : QColor(Qt::white);
	p.setPen(fg);
	if (small.isEmpty()) {
		QFont f = fontOf(d, r.height() * 0.58);
		const double w = QFontMetricsF(f).horizontalAdvance(big);
		if (w > r.width() * 0.88)
			f.setPixelSize(std::max(1, int(f.pixelSize() * r.width() * 0.88 / w)));
		p.setFont(f);
		p.drawText(r, Qt::AlignCenter, big);
		return;
	}
	QFont fs = fontOf(d, r.height() * 0.2);
	fs.setWeight(QFont::Normal);
	fs.setLetterSpacing(QFont::PercentageSpacing, 112);
	p.setFont(fs);
	QColor dim = fg;
	dim.setAlphaF(0.75);
	p.setPen(dim);
	p.drawText(QRectF(0, r.height() * 0.08, r.width(), r.height() * 0.3), Qt::AlignCenter, small.toUpper());
	QFont f = fontOf(d, r.height() * 0.5);
	const double w = QFontMetricsF(f).horizontalAdvance(big);
	if (w > r.width() * 0.88)
		f.setPixelSize(std::max(1, int(f.pixelSize() * r.width() * 0.88 / w)));
	p.setFont(f);
	p.setPen(fg);
	p.drawText(QRectF(0, r.height() * 0.32, r.width(), r.height() * 0.62), Qt::AlignCenter, big);
}

static QPainterPath shapePath(const QString &shape, const QRectF &r, double radius)
{
	QPainterPath path;
	if (shape == "cercle") {
		path.addEllipse(r);
	} else if (shape == "arrondi") {
		const double k = std::min(radius, std::min(r.width(), r.height()) / 2);
		path.addRoundedRect(r, k, k);
	} else if (shape == "triangle") {
		path.moveTo(r.center().x(), r.top());
		path.lineTo(r.bottomRight());
		path.lineTo(r.bottomLeft());
		path.closeSubpath();
	} else if (shape == "ligne") {
		const double t = std::max(2.0, r.height());
		path.addRoundedRect(QRectF(r.left(), r.center().y() - t / 2, r.width(), t), t / 2, t / 2);
	} else if (shape == "fleche") {
		const double hw = r.height() * 0.5, sh = r.height() * 0.22;
		const double tip = std::max(r.left(), r.right() - hw * 1.2);
		path.moveTo(r.left(), r.center().y() - sh);
		path.lineTo(tip, r.center().y() - sh);
		path.lineTo(tip, r.top());
		path.lineTo(r.right(), r.center().y());
		path.lineTo(tip, r.bottom());
		path.lineTo(tip, r.center().y() + sh);
		path.lineTo(r.left(), r.center().y() + sh);
		path.closeSubpath();
	} else if (shape == "etoile") {
		const QPointF c = r.center();
		const double ro = std::min(r.width(), r.height()) / 2, ri = ro * 0.45;
		for (int i = 0; i < 10; ++i) {
			const double a = -M_PI / 2 + i * M_PI / 5, rr = i % 2 ? ri : ro;
			const QPointF pt(c.x() + std::cos(a) * rr * r.width() / (2 * ro), c.y() + std::sin(a) * rr * r.height() / (2 * ro));
			i ? path.lineTo(pt) : path.moveTo(pt);
		}
		path.closeSubpath();
	} else {
		path.addRect(r);
	}
	return path;
}

QImage draw(obs_data_t *d, double t, const QVector<float> &levels)
{
	const int W = std::clamp(int(obs_data_get_int(d, "w")), 8, 3840);
	const int H = std::clamp(int(obs_data_get_int(d, "h")), 2, 2160);
	QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	const QString kind = QString::fromUtf8(obs_data_get_string(d, "kind"));
	const QString lab = QString::fromUtf8(obs_data_get_string(d, "label"));
	const QColor c1 = color(d, "color"), c2 = color(d, "color2");

	if (kind == "horloge") {
		const QString fmt = QString::fromUtf8(obs_data_get_string(d, "format"));
		const QDateTime now = QDateTime::currentDateTime();
		QString txt;
		if (fmt == "date")
			txt = QLocale(QLocale::French).toString(now.date(), "dddd d MMMM");
		else
			txt = now.toString(fmt.isEmpty() ? "HH:mm" : fmt);
		pillText(p, d, img.size(), txt, lab);
	} else if (kind == "rebours") {
		const QString target = QString::fromUtf8(obs_data_get_string(d, "target")).trimmed();
		qint64 left;
		if (target.contains(':')) {
			const QTime at = QTime::fromString(target, target.count(':') == 2 ? "H:mm:ss" : "H:mm");
			left = QTime::currentTime().secsTo(at.isValid() ? at : QTime(0, 0));
			if (left < -12 * 3600)
				left += 24 * 3600;
		} else {
			left = qint64(std::ceil(target.toDouble() - t));
		}
		if (left <= 0) {
			const QString end = QString::fromUtf8(obs_data_get_string(d, "text"));
			pillText(p, d, img.size(), end.isEmpty() ? QString("00:00") : end, QString());
		} else {
			pillText(p, d, img.size(), hms(left), lab);
		}
	} else if (kind == "chrono") {
		const double s = std::max(0.0, t);
		const qint64 secs = qint64(s);
		const int tenth = int((s - secs) * 10);
		pillText(p, d, img.size(), hms(secs) + QString(".%1").arg(tenth), lab);
	} else if (kind == "forme") {
		const QString shape = QString::fromUtf8(obs_data_get_string(d, "shape"));
		const double border = double(obs_data_get_int(d, "border"));
		const QRectF r = QRectF(0, 0, W, H).adjusted(border / 2 + 1, border / 2 + 1, -border / 2 - 1, -border / 2 - 1);
		const QPainterPath path = shapePath(shape, r, double(obs_data_get_int(d, "radius")));
		p.setBrush(c1.isValid() ? c1 : QColor("#1A5BFF"));
		p.setPen(border > 0 ? QPen(c2.isValid() ? c2 : QColor(Qt::white), border, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)
				   : QPen(Qt::NoPen));
		p.drawPath(path);
	} else if (kind == "degrade") {
		const double a = double(obs_data_get_int(d, "angle")) * M_PI / 180.0;
		const QPointF c(W / 2.0, H / 2.0);
		const double len = (std::abs(std::cos(a)) * W + std::abs(std::sin(a)) * H) / 2;
		QLinearGradient g(c - QPointF(std::cos(a), std::sin(a)) * len, c + QPointF(std::cos(a), std::sin(a)) * len);
		g.setColorAt(0, c1.isValid() ? c1 : QColor("#1A5BFF"));
		g.setColorAt(1, c2.isValid() ? c2 : QColor("#070B24"));
		p.fillRect(img.rect(), g);
	} else if (kind == "qr") {
		const QString url = QString::fromUtf8(obs_data_get_string(d, "url"));
		const double pad = W * 0.07;
		const double labH = lab.isEmpty() ? 0 : H * 0.16;
		const QRectF card(0, 0, W, H);
		p.setPen(Qt::NoPen);
		p.setBrush(Qt::white);
		p.drawRoundedRect(card, W * 0.08, W * 0.08);
		const double side = std::min(W - 2 * pad, H - 2 * pad - labH);
		const QImage q = qrImage(url.isEmpty() ? QString(" ") : url, int(side), true);
		p.drawImage(QRectF((W - side) / 2, pad, side, side), q);
		if (!lab.isEmpty()) {
			p.setPen(c2.isValid() ? c2 : QColor("#070B24"));
			QFont f = fontOf(d, labH * 0.55);
			p.setFont(f);
			p.drawText(QRectF(0, pad + side, W, H - pad - side), Qt::AlignCenter, lab);
		}
	} else if (kind == "defilant") {
		const QRectF r(0, 0, W, H);
		const QColor bg = color(d, "bg");
		if (bg.isValid())
			p.fillRect(r, bg);
		double x0 = 0;
		if (!lab.isEmpty()) {
			QFont lf = fontOf(d, H * 0.42);
			const double lw = QFontMetricsF(lf).horizontalAdvance(lab) + H * 0.8;
			x0 = lw;
		}
		const QString text = QString::fromUtf8(obs_data_get_string(d, "text")) + QStringLiteral("     ·     ");
		QFont f = fontOf(d, H * 0.46);
		f.setWeight(QFont::Medium);
		p.setFont(f);
		const double tw = std::max(1.0, QFontMetricsF(f).horizontalAdvance(text));
		const double speed = std::max<long long>(10, obs_data_get_int(d, "speed"));
		const double off = std::fmod(t * speed, tw);
		p.save();
		p.setClipRect(QRectF(x0, 0, W - x0, H));
		p.setPen(c1.isValid() ? c1 : QColor(Qt::white));
		for (double x = x0 - off; x < W; x += tw)
			p.drawText(QRectF(x, 0, tw, H), Qt::AlignVCenter | Qt::AlignLeft, text);
		p.restore();
		if (!lab.isEmpty()) {
			p.setPen(Qt::NoPen);
			p.setBrush(c2.isValid() ? c2 : QColor("#1A5BFF"));
			p.drawRect(QRectF(0, 0, x0, H));
			p.setPen(Qt::white);
			QFont lf = fontOf(d, H * 0.42);
			lf.setLetterSpacing(QFont::PercentageSpacing, 108);
			p.setFont(lf);
			p.drawText(QRectF(0, 0, x0, H), Qt::AlignCenter, lab.toUpper());
		}
	} else if (kind == "visualiseur") {
		const QString style = QString::fromUtf8(obs_data_get_string(d, "style"));
		const QColor bg = color(d, "bg");
		if (bg.isValid())
			p.fillRect(img.rect(), bg);
		const int n = levels.isEmpty() ? 32 : int(levels.size());
		auto level = [&](int i) {
			if (!levels.isEmpty())
				return std::clamp(levels[i], 0.f, 1.f);
			// Preview without sound: a calm wave.
			return float(0.25 + 0.2 * std::sin(i * 0.7 + t * 3) + 0.15 * std::sin(i * 0.23 - t * 2));
		};
		QLinearGradient g(0, H, 0, 0);
		g.setColorAt(0, c2.isValid() ? c2 : QColor("#1A5BFF"));
		g.setColorAt(1, c1.isValid() ? c1 : QColor("#7EA6FF"));
		p.setPen(Qt::NoPen);
		p.setBrush(g);
		if (style == "onde") {
			QPainterPath top, bottom;
			for (int i = 0; i < n; ++i) {
				const double x = W * (i + 0.5) / n, a = level(i) * H * 0.46;
				i ? top.lineTo(x, H / 2.0 - a) : top.moveTo(x, H / 2.0 - a);
			}
			for (int i = n - 1; i >= 0; --i)
				top.lineTo(W * (i + 0.5) / n, H / 2.0 + level(i) * H * 0.46);
			top.closeSubpath();
			p.drawPath(top);
		} else if (style == "cercle") {
			const QPointF c(W / 2.0, H / 2.0);
			const double r0 = std::min(W, H) * 0.22, r1 = std::min(W, H) * 0.5;
			QPen pen(QBrush(g), std::max(2.0, 2 * M_PI * r0 / n * 0.55), Qt::SolidLine, Qt::RoundCap);
			p.setPen(pen);
			for (int i = 0; i < n; ++i) {
				const double a = -M_PI / 2 + 2 * M_PI * i / n, len = r0 + (r1 - r0) * level(i);
				p.drawLine(c + QPointF(std::cos(a), std::sin(a)) * r0, c + QPointF(std::cos(a), std::sin(a)) * len);
			}
		} else {
			const double bw = double(W) / n;
			for (int i = 0; i < n; ++i) {
				const double h = std::max(bw * 0.6, double(level(i)) * H);
				p.drawRoundedRect(QRectF(i * bw + bw * 0.18, (H - h) / 2, bw * 0.64, h), bw * 0.3, bw * 0.3);
			}
		}
	}
	p.end();
	return img;
}

// libobs source -------------------------------------------------------------

namespace {
constexpr int kBands = 32;

struct Data {
	obs_source_t *self = nullptr;
	obs_data_t *settings = nullptr; // own copy, read by the drawing thread
	std::mutex lock;
	std::vector<uint8_t> pending;
	uint32_t w = 0, h = 0;
	bool dirty = false;
	gs_texture_t *texture = nullptr;
	uint32_t texW = 0, texH = 0;
	double t = 0;           // seconds since shown (countdown, stopwatch, ticker)
	bool paused = false;
	QString lastKey;        // what was drawn last (redraw only on change)
	double lastDraw = -1;
	// Visualiser
	std::mutex audioLock;
	obs_weak_source_t *audio = nullptr;
	QString audioName;
	std::vector<float> ring; // mono samples
	QVector<float> levels = QVector<float>(kBands, 0.f);
	double lastLookup = -10;
	std::atomic<bool> relook{true};
	std::atomic<uint32_t> cw{640}, ch{180};
};

const char *getName(void *) { return "Élément StudioSpace"; }

void onAudio(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
{
	auto *d = static_cast<Data *>(param);
	if (!audio || !audio->data[0])
		return;
	const float *l = reinterpret_cast<const float *>(audio->data[0]);
	const float *r = audio->data[1] ? reinterpret_cast<const float *>(audio->data[1]) : l;
	std::lock_guard<std::mutex> g(d->audioLock);
	for (uint32_t i = 0; i < audio->frames; ++i)
		d->ring.push_back(muted ? 0.f : 0.5f * (l[i] + r[i]));
	if (d->ring.size() > 4096)
		d->ring.erase(d->ring.begin(), d->ring.end() - 2048);
}

void detachAudio(Data *d)
{
	if (!d->audio)
		return;
	if (obs_source_t *s = obs_weak_source_get_source(d->audio)) {
		obs_source_remove_audio_capture_callback(s, onAudio, d);
		obs_source_release(s);
	}
	obs_weak_source_release(d->audio);
	d->audio = nullptr;
}

void fft(std::vector<std::complex<float>> &a)
{
	const size_t n = a.size();
	for (size_t i = 1, j = 0; i < n; ++i) {
		size_t bit = n >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
			std::swap(a[i], a[j]);
	}
	for (size_t len = 2; len <= n; len <<= 1) {
		const float ang = float(-2 * M_PI / double(len));
		const std::complex<float> wl(std::cos(ang), std::sin(ang));
		for (size_t i = 0; i < n; i += len) {
			std::complex<float> w(1);
			for (size_t k = 0; k < len / 2; ++k) {
				const auto u = a[i + k], v = a[i + k + len / 2] * w;
				a[i + k] = u + v;
				a[i + k + len / 2] = u - v;
				w *= wl;
			}
		}
	}
}

// 32 bands from 60 Hz to 12 kHz, spaced like the ear hears them.
void updateLevels(Data *d, double dt)
{
	std::vector<float> s;
	{
		std::lock_guard<std::mutex> g(d->audioLock);
		if (d->ring.size() >= 1024)
			s.assign(d->ring.end() - 1024, d->ring.end());
	}
	QVector<float> target(kBands, 0.f);
	if (!s.empty()) {
		std::vector<std::complex<float>> a(1024);
		for (size_t i = 0; i < 1024; ++i)
			a[i] = s[i] * float(0.5 - 0.5 * std::cos(2 * M_PI * double(i) / 1023.0));
		fft(a);
		const double rate = 48000;
		for (int b = 0; b < kBands; ++b) {
			const double f0 = 60 * std::pow(200.0, double(b) / kBands), f1 = 60 * std::pow(200.0, double(b + 1) / kBands);
			int i0 = std::max(1, int(f0 / rate * 1024)), i1 = std::max(i0 + 1, int(f1 / rate * 1024));
			float m = 0;
			for (int i = i0; i < i1 && i < 512; ++i)
				m = std::max(m, std::abs(a[size_t(i)]));
			const float db = 20.f * std::log10(std::max(1e-6f, m / 64.f));
			target[b] = std::clamp((db + 54.f) / 54.f, 0.f, 1.f);
		}
	}
	// Up fast, down slowly, like a real meter.
	const float fall = float(std::clamp(dt * 3.0, 0.0, 1.0));
	for (int b = 0; b < kBands; ++b)
		d->levels[b] = target[b] > d->levels[b] ? target[b] : d->levels[b] + (target[b] - d->levels[b]) * fall;
}

void attachAudio(Data *d, obs_data_t *settings)
{
	const QString want = QString::fromUtf8(obs_data_get_string(settings, "audio"));
	if (want == d->audioName && (d->audio || want.isEmpty()))
		return;
	detachAudio(d);
	d->audioName = want;
	if (want.isEmpty())
		return;
	obs_source_t *s = obs_get_source_by_name(want.toUtf8().constData());
	if (!s)
		return;
	d->audio = obs_source_get_weak_source(s);
	obs_source_add_audio_capture_callback(s, onAudio, d);
	obs_source_release(s);
}

void *createData(obs_data_t *settings, obs_source_t *source)
{
	auto *d = new Data;
	d->self = source;
	d->settings = obs_data_create();
	obs_data_apply(d->settings, settings);
	d->cw = uint32_t(std::clamp(int(obs_data_get_int(settings, "w")), 8, 3840));
	d->ch = uint32_t(std::clamp(int(obs_data_get_int(settings, "h")), 2, 2160));
	return d;
}

void destroy(void *data)
{
	auto *d = static_cast<Data *>(data);
	detachAudio(d);
	obs_enter_graphics();
	gs_texture_destroy(d->texture);
	obs_leave_graphics();
	obs_data_release(d->settings);
	delete d;
}

void update(void *data, obs_data_t *settings)
{
	auto *d = static_cast<Data *>(data);
	std::lock_guard<std::mutex> g(d->lock);
	obs_data_release(d->settings);
	d->settings = obs_data_create();
	obs_data_apply(d->settings, settings);
	d->cw = uint32_t(std::clamp(int(obs_data_get_int(settings, "w")), 8, 3840));
	d->ch = uint32_t(std::clamp(int(obs_data_get_int(settings, "h")), 2, 2160));
	d->lastKey.clear();
	d->relook = true; // look the audio source up again
}

uint32_t width(void *data) { return static_cast<Data *>(data)->cw; }
uint32_t height(void *data) { return static_cast<Data *>(data)->ch; }

void tick(void *data, float seconds)
{
	auto *d = static_cast<Data *>(data);
	if (!d->paused)
		d->t += seconds;
	obs_data_t *s;
	{
		std::lock_guard<std::mutex> g(d->lock);
		s = d->settings;
		obs_data_addref(s);
	}
	const QString kind = QString::fromUtf8(obs_data_get_string(s, "kind"));
	QString key;
	bool animated = false;
	if (kind == "horloge")
		key = QTime::currentTime().toString("HHmmss");
	else if (kind == "rebours")
		key = QString::number(qint64(d->t)) + QTime::currentTime().toString("HHmmss");
	else if (kind == "chrono")
		key = QString::number(qint64(d->t * 10));
	else if (kind == "defilant" || kind == "visualiseur")
		animated = true;
	else
		key = "static";
	if (kind == "visualiseur") {
		const double now = double(os_gettime_ns()) / 1e9;
		if (d->relook.exchange(false) || (!d->audio && now - d->lastLookup > 2)) {
			d->lastLookup = now;
			d->audioName = "\x01"; // force a new lookup
			attachAudio(d, s);
		}
		updateLevels(d, seconds);
	}
	if (!animated && key == d->lastKey) {
		obs_data_release(s);
		return;
	}
	d->lastKey = key;
	const QImage img = draw(s, d->t, kind == "visualiseur" && d->audio ? d->levels : QVector<float>());
	obs_data_release(s);
	std::lock_guard<std::mutex> g(d->lock);
	d->w = uint32_t(img.width());
	d->h = uint32_t(img.height());
	d->pending.resize(size_t(d->w) * d->h * 4);
	for (uint32_t y = 0; y < d->h; ++y)
		memcpy(d->pending.data() + size_t(y) * d->w * 4, img.constScanLine(int(y)), size_t(d->w) * 4);
	d->dirty = true;
}

void render(void *data, gs_effect_t *)
{
	auto *d = static_cast<Data *>(data);
	{
		std::lock_guard<std::mutex> g(d->lock);
		if (d->dirty && d->w && d->h) {
			const uint8_t *bits = d->pending.data();
			if (!d->texture || d->texW != d->w || d->texH != d->h) {
				gs_texture_destroy(d->texture);
				d->texture = gs_texture_create(d->w, d->h, GS_BGRA, 1, &bits, GS_DYNAMIC);
				d->texW = d->w;
				d->texH = d->h;
			} else {
				gs_texture_set_image(d->texture, bits, d->w * 4, false);
			}
			d->dirty = false;
		}
	}
	if (!d->texture)
		return;
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_PREMULTIPLIED_ALPHA);
	gs_eparam_t *image = gs_effect_get_param_by_name(effect, "image");
	gs_effect_set_texture(image, d->texture);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(d->texture, 0, d->texW, d->texH);
}

void activate(void *data)
{
	auto *d = static_cast<Data *>(data);
	std::lock_guard<std::mutex> g(d->lock);
	const QString kind = QString::fromUtf8(obs_data_get_string(d->settings, "kind"));
	// The countdown starts when its scene goes on air, unless it counts to an hour.
	if (kind == "rebours" || kind == "chrono")
		d->t = 0;
}

void getDefaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "w", 640);
	obs_data_set_default_int(settings, "h", 180);
	obs_data_set_default_string(settings, "font", "Sora");
}
} // namespace

void registerSource()
{
	obs_source_info info = {};
	info.id = "studiospace_element";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = getName;
	info.create = createData;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = getDefaults;
	info.get_width = width;
	info.get_height = height;
	info.video_tick = tick;
	info.video_render = render;
	info.activate = activate;
	obs_register_source(&info);
}

bool isElement(obs_source_t *src)
{
	const char *id = src ? obs_source_get_unversioned_id(src) : nullptr;
	return id && strcmp(id, "studiospace_element") == 0;
}

QString kindOf(obs_source_t *src)
{
	if (!isElement(src))
		return {};
	obs_data_t *s = obs_source_get_settings(src);
	const QString k = QString::fromUtf8(obs_data_get_string(s, "kind"));
	obs_data_release(s);
	return k;
}

void restart(obs_source_t *src)
{
	if (!isElement(src))
		return;
	if (auto *d = static_cast<Data *>(obs_obj_get_data(src))) {
		d->t = 0;
		d->paused = false;
	}
}

void togglePause(obs_source_t *src)
{
	if (!isElement(src))
		return;
	if (auto *d = static_cast<Data *>(obs_obj_get_data(src)))
		d->paused = !d->paused;
}

} // namespace element
