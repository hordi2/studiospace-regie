#include "habillage.h"
#include "undo.h"
#include "ui/i18n.h"
#include "overlaysource.h"
#include "appsettings.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <algorithm>
#include <cmath>

namespace {

const QColor kBlue("#1A5BFF");
const QColor kNight("#070B24");
const QColor kNightLight("#0D1846");
const QColor kSky("#7EA6FF");
const QColor kRed("#FF3D57");

constexpr qint64 kAnimMs = 450;

float ease(float a) { return 1.f - std::pow(1.f - std::clamp(a, 0.f, 1.f), 3.f); }

QFont font(const char *family, double px, QFont::Weight w, double spacing = 0)
{
	QFont f(family);
	f.setPixelSize(std::max(1, int(std::lround(px))));
	f.setWeight(w);
	if (spacing != 0)
		f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
	f.setHintingPreference(QFont::PreferNoHinting);
	return f;
}

// Lays out wrapped text in a width; returns the lines' total height.
double wrapHeight(const QString &text, const QFont &f, double width, int *lines = nullptr)
{
	QTextLayout layout(text, f);
	layout.beginLayout();
	double h = 0;
	int n = 0;
	const double lh = QFontMetricsF(f).lineSpacing();
	while (true) {
		QTextLine line = layout.createLine();
		if (!line.isValid())
			break;
		line.setLineWidth(width);
		h += lh;
		++n;
	}
	layout.endLayout();
	if (lines)
		*lines = n;
	return h;
}

void drawWrapped(QPainter &p, const QString &text, const QFont &f, const QRectF &box, bool center)
{
	QTextLayout layout(text, f);
	QTextOption opt;
	opt.setAlignment(center ? Qt::AlignHCenter : Qt::AlignLeft);
	opt.setWrapMode(QTextOption::WordWrap);
	layout.setTextOption(opt);
	layout.beginLayout();
	double y = 0;
	const double lh = QFontMetricsF(f).lineSpacing();
	while (true) {
		QTextLine line = layout.createLine();
		if (!line.isValid())
			break;
		line.setLineWidth(box.width());
		line.setPosition(QPointF(0, y));
		y += lh;
	}
	layout.endLayout();
	layout.draw(&p, box.topLeft());
}

// Biggest font size (down to minPx) at which the text fits the box.
QFont fitFont(const QString &text, const char *family, QFont::Weight w, double maxPx, double minPx,
	      const QSizeF &box)
{
	double px = maxPx;
	while (px > minPx) {
		QFont f = font(family, px, w);
		if (wrapHeight(text, f, box.width()) <= box.height())
			return f;
		px *= 0.93;
	}
	return font(family, minPx, w);
}

// A tilted sticker pill, as in the interface and the documents.
void sticker(QPainter &p, const QPointF &center, const QString &text, const QColor &bg, const QColor &fg,
	     double s, double angle)
{
	if (text.isEmpty())
		return;
	const QFont f = font("Sora", 19 * s, QFont::Bold, 1.5 * s);
	const QString t = text.toUpper();
	const double w = QFontMetricsF(f).horizontalAdvance(t) + 34 * s;
	const double h = 36 * s;
	p.save();
	p.translate(center);
	p.rotate(angle);
	p.setPen(Qt::NoPen);
	p.setBrush(bg);
	p.drawRoundedRect(QRectF(-w / 2, -h / 2, w, h), h / 2, h / 2);
	p.setPen(fg);
	p.setFont(f);
	p.drawText(QRectF(-w / 2, -h / 2, w, h), Qt::AlignCenter, t);
	p.restore();
}

GraphicKind kindFromId(const QString &id)
{
	for (GraphicKind k : {GraphicKind::NameBar, GraphicKind::Verse, GraphicKind::Subtitle, GraphicKind::Logo,
			      GraphicKind::LiveTag, GraphicKind::Ticker, GraphicKind::Image, GraphicKind::Text})
		if (Habillage::kindId(k) == id)
			return k;
	return GraphicKind::NameBar;
}

QPixmap logoFor(const QString &path, const QPixmap &fallback)
{
	static QHash<QString, QPixmap> cache;
	if (path.isEmpty() || !QFileInfo::exists(path))
		return fallback;
	auto it = cache.find(path);
	if (it == cache.end())
		it = cache.insert(path, QPixmap(path));
	return it->isNull() ? fallback : *it;
}

// Height of the subtitle box, to keep name bars and verses above it.
double subtitleBoxHeight(const Graphic &g, double W, double s)
{
	if (g.text.isEmpty())
		return 0;
	const QFont f = font("DM Sans", 38 * s, QFont::Medium);
	return wrapHeight(g.text, f, W * 0.68) + 32 * s;
}

// Height of the verse card, to keep the name bar above it.
double verseCardHeight(const Graphic &g, double W, double s)
{
	const double cw = std::min(1560 * s, W - 160 * s);
	const double padX = 64 * s;
	const QFont refF = font("Sora", 26 * s, QFont::DemiBold, 3 * s);
	const double refH = g.title.isEmpty() ? 0 : QFontMetricsF(refF).height() + 12 * s;
	const QFont textF = fitFont(g.text, "Sora", QFont::Light, 42 * s, 24 * s, QSizeF(cw - 2 * padX, 168 * s));
	return 44 * s + refH + wrapHeight(g.text, textF, cw - 2 * padX) + 42 * s;
}

} // namespace

Habillage::Habillage(uint32_t width, uint32_t height, QObject *parent)
	: QObject(parent), m_w(width), m_h(height)
{
	m_logo = QPixmap(":/images/logo_bleu_texteblanc_capsule.png");
	m_ribbon = QPixmap(":/images/icone_principale_ruban.png");
	m_frame = QImage(int(m_w), int(m_h), QImage::Format_ARGB32_Premultiplied);
	m_frame.fill(Qt::transparent);
	m_source = overlay_source::create("Habillage", m_w, m_h);
	if (m_source)
		obs_set_output_source(kChannel, m_source);
	m_clock.start();
	m_timer.setInterval(33);
	m_timer.setTimerType(Qt::PreciseTimer);
	connect(&m_timer, &QTimer::timeout, this, &Habillage::tick);
}

Habillage::~Habillage()
{
	if (m_source) {
		obs_set_output_source(kChannel, nullptr);
		obs_source_release(m_source);
		for (Shape &sh : m_shapes)
			obs_source_release(sh.source);
	}
}

QString Habillage::kindLabel(GraphicKind k)
{
	switch (k) {
	case GraphicKind::NameBar: return T("Bandeau nom");
	case GraphicKind::Verse: return T("Verset");
	case GraphicKind::Subtitle: return T("Sous-titre");
	case GraphicKind::Logo: return T("Logo");
	case GraphicKind::LiveTag: return T("Étiquette direct");
	case GraphicKind::Ticker: return T("Bandeau défilant");
	case GraphicKind::Image: return T("Image importée");
	case GraphicKind::Text: return T("Texte libre");
	}
	return {};
}

QString Habillage::kindId(GraphicKind k)
{
	switch (k) {
	case GraphicKind::NameBar: return "nom";
	case GraphicKind::Verse: return "verset";
	case GraphicKind::Subtitle: return "soustitre";
	case GraphicKind::Logo: return "logo";
	case GraphicKind::LiveTag: return "direct";
	case GraphicKind::Ticker: return "defilant";
	case GraphicKind::Image: return "image";
	case GraphicKind::Text: return "texte";
	}
	return {};
}

QString Habillage::importImage(const QString &file)
{
	QFile in(file);
	if (!in.open(QIODevice::ReadOnly))
		return file;
	const QByteArray data = in.readAll();
	const QString dir = appsettings::folder() + "/habillages";
	QDir().mkpath(dir);
	// Same picture brought twice = same copy.
	const QString hash = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex().left(10));
	const QFileInfo fi(file);
	const QString target = dir + "/" + fi.completeBaseName() + "-" + hash + "." + fi.suffix().toLower();
	if (!QFileInfo::exists(target)) {
		QFile out(target);
		if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size())
			return file;
	}
	return target;
}

QStringList Habillage::placeIds() { return {"plein", "hg", "hd", "bg", "bd", "centre", "bc"}; }

QString Habillage::placeLabel(const QString &id)
{
	if (id == "hg")
		return T("En haut à gauche");
	if (id == "hd")
		return T("En haut à droite");
	if (id == "bg")
		return T("En bas à gauche");
	if (id == "bd")
		return T("En bas à droite");
	if (id == "centre")
		return T("Au centre");
	if (id == "bc")
		return T("En bas au centre");
	return T("Plein écran");
}

Graphic Habillage::example(GraphicKind k)
{
	Graphic g;
	g.kind = k;
	switch (k) {
	case GraphicKind::NameBar:
		g.title = "Grâce Mukendi";
		g.text = "Animatrice · StudioSpace";
		g.tag = "Invitée";
		break;
	case GraphicKind::Verse:
		g.title = "Jean 3:16";
		g.text = "Car Dieu a tant aimé le monde qu'il a donné son Fils unique, afin que quiconque croit "
			 "en lui ne périsse point, mais qu'il ait la vie éternelle.";
		g.tag = "Verset du jour";
		break;
	case GraphicKind::Subtitle:
		g.text = "Bienvenue à toutes et à tous sur StudioSpace.";
		g.tag = "FR";
		break;
	case GraphicKind::Logo:
		break;
	case GraphicKind::LiveTag:
		g.title = "En direct";
		break;
	case GraphicKind::Image:
		g.title = "Mon habillage";
		break;
	case GraphicKind::Text:
		g.text = "Merci de nous suivre !";
		g.place = "hg";
		g.size = 44;
		break;
	case GraphicKind::Ticker:
		g.title = "Info";
		g.text = "Suivez-nous sur YouTube, Facebook, Instagram et TikTok · Réservez votre studio sur "
			 "studiospace";
		break;
	}
	return g;
}

QVector<Graphic> Habillage::plain() const
{
	QVector<Graphic> out = m_graphics;
	for (Graphic &g : out) {
		g.onAir = false;
		g.anim = 0;
	}
	return out;
}

void Habillage::restore(const QVector<Graphic> &list)
{
	// A graphic still in the same place keeps its live state.
	QVector<Graphic> next = list;
	for (int i = 0; i < next.size(); ++i)
		if (i < m_graphics.size() && m_graphics[i].kind == next[i].kind) {
			next[i].onAir = m_graphics[i].onAir;
			next[i].anim = m_graphics[i].anim;
		}
	bool wasOn = false;
	for (const Graphic &g : m_graphics)
		wasOn = wasOn || g.onAir;
	m_graphics = next;
	ensureRunning();
	render();
	emit listReplaced();
	emit changed();
	if (wasOn)
		emit onAirChanged();
}

void Habillage::record(const QString &label, const QVector<Graphic> &before, const QString &key)
{
	if (!m_undo || m_undo->replaying())
		return;
	const QVector<Graphic> after = plain();
	m_undo->push(label, [this, before] { restore(before); }, [this, after] { restore(after); }, key);
}

int Habillage::add(const Graphic &g)
{
	const QVector<Graphic> before = plain();
	Graphic copy = g;
	copy.onAir = false;
	copy.anim = 0;
	m_graphics.append(copy);
	record(T("ajout d'un graphique"), before);
	emit changed();
	return int(m_graphics.size()) - 1;
}

void Habillage::update(int i, const Graphic &g)
{
	if (i < 0 || i >= m_graphics.size())
		return;
	const QVector<Graphic> before = plain();
	Graphic &cur = m_graphics[i];
	const bool kindChanged = cur.kind != g.kind;
	cur.title = g.title;
	cur.text = g.text;
	cur.tag = g.tag;
	cur.place = g.place;
	cur.size = g.size;
	cur.kind = g.kind;
	if (kindChanged && cur.onAir) {
		cur.onAir = false;
		setOnAir(i, true);
	}
	record(T("modification du graphique"), before, QString("graphique:%1").arg(i));
	render();
	emit changed();
}

void Habillage::remove(int i)
{
	if (i < 0 || i >= m_graphics.size())
		return;
	const QVector<Graphic> before = plain();
	const bool wasOn = m_graphics[i].onAir || m_graphics[i].anim > 0;
	m_graphics.removeAt(i);
	record(T("suppression du graphique"), before);
	render();
	emit changed();
	if (wasOn)
		emit onAirChanged();
}

void Habillage::setOnAir(int i, bool on)
{
	if (i < 0 || i >= m_graphics.size() || m_graphics[i].onAir == on)
		return;
	if (on && m_graphics[i].kind != GraphicKind::Image &&
	    m_graphics[i].kind != GraphicKind::Text) // one of each kind at a time
		for (int j = 0; j < m_graphics.size(); ++j)
			if (j != i && m_graphics[j].kind == m_graphics[i].kind)
				m_graphics[j].onAir = false;
	m_graphics[i].onAir = on;
	ensureRunning();
	emit onAirChanged();
}

void Habillage::hideAll()
{
	for (Graphic &g : m_graphics)
		g.onAir = false;
	ensureRunning();
	emit onAirChanged();
}

void Habillage::stepVerse(int direction)
{
	QVector<int> verses;
	for (int i = 0; i < m_graphics.size(); ++i)
		if (m_graphics[i].kind == GraphicKind::Verse)
			verses << i;
	if (verses.isEmpty())
		return;
	const int cur = verses.indexOf(onAirOfKind(GraphicKind::Verse));
	int next = cur < 0 ? (direction > 0 ? 0 : int(verses.size()) - 1) : cur + direction;
	if (next < 0 || next >= verses.size()) { // past the end: take the verse off
		setOnAir(verses[cur], false);
		return;
	}
	setOnAir(verses[next], true);
}

int Habillage::onAirOfKind(GraphicKind k) const
{
	for (int i = 0; i < m_graphics.size(); ++i)
		if (m_graphics[i].kind == k && m_graphics[i].onAir)
			return i;
	return -1;
}

void Habillage::setSpeakerNote(const QString &n)
{
	if (n == m_note)
		return;
	m_note = n;
	emit changed();
}

void Habillage::ensureRunning()
{
	if (!m_timer.isActive()) {
		m_lastTick = m_clock.elapsed();
		m_timer.start();
	}
	tick();
}

void Habillage::tick()
{
	const qint64 now = m_clock.elapsed();
	const float step = float(now - m_lastTick) / float(kAnimMs);
	m_lastTick = now;
	bool moving = false, alive = false;
	for (Graphic &g : m_graphics) {
		const float target = g.onAir ? 1.f : 0.f;
		if (g.anim != target) {
			g.anim = g.onAir ? std::min(1.f, g.anim + step) : std::max(0.f, g.anim - step);
			moving = true;
		}
		// The ticker scrolls and the live dot pulses: keep drawing them.
		if (g.anim > 0 && (g.kind == GraphicKind::Ticker || g.kind == GraphicKind::LiveTag))
			alive = true;
	}
	render();
	if (!moving && !alive)
		m_timer.stop();
}

void Habillage::render()
{
	m_frame.fill(Qt::transparent);
	{
		QPainter p(&m_frame);
		paint(p, m_frame.size());
	}
	overlay_source::setImage(m_source, m_frame);
	for (int i = 0; i < m_shapes.size(); ++i) {
		Shape &sh = m_shapes[i];
		if (i > 0 && !sh.active) // the 9:16 one also when off: its window shows it
			continue;
		sh.frame.fill(Qt::transparent);
		{
			QPainter p(&sh.frame);
			paint(p, sh.frame.size());
		}
		overlay_source::setImage(sh.source, sh.frame);
	}
}

obs_source_t *Habillage::verticalSource(const QSize &size)
{
	for (const Shape &sh : m_shapes)
		if (sh.frame.size() == size)
			return sh.source;
	Shape sh;
	sh.frame = QImage(size, QImage::Format_ARGB32_Premultiplied);
	sh.frame.fill(Qt::transparent);
	const QString name = QString("Habillage %1x%2").arg(size.width()).arg(size.height());
	sh.source = overlay_source::create(name.toUtf8().constData(), uint32_t(size.width()), uint32_t(size.height()));
	m_shapes.push_back(sh);
	return sh.source;
}

void Habillage::setVerticalActive(const QSize &size, bool on)
{
	for (Shape &sh : m_shapes)
		if (sh.frame.size() == size)
			sh.active = on;
	m_vActive = false;
	for (const Shape &sh : m_shapes)
		m_vActive = m_vActive || sh.active;
	render();
}

float Habillage::bottomInset(const QSize &size) const
{
	float inset = 0;
	for (const Graphic &g : m_graphics)
		if (g.kind == GraphicKind::Ticker)
			inset = std::max(inset, ease(g.anim) * 64.f * float(std::min(size.width(), size.height())) / 1080.f);
	return inset;
}

void Habillage::paint(QPainter &p, const QSize &size) const
{
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	// Back to front: the ticker sits under the name bars and verses.
	for (GraphicKind k : {GraphicKind::Image, GraphicKind::Text, GraphicKind::Ticker, GraphicKind::Logo, GraphicKind::LiveTag, GraphicKind::Subtitle,
			      GraphicKind::Verse, GraphicKind::NameBar})
		for (const Graphic &g : m_graphics)
			if (g.kind == k && g.anim > 0)
				paintOne(p, size, g, g.anim);
}

void Habillage::paintOne(QPainter &p, const QSize &size, const Graphic &g, float anim) const
{
	const double W = size.width(), H = size.height();
	// Same size of text on 16:9 and on the vertical 9:16 picture.
	const double s = std::min(W, H) / 1080.0;
	const double e = ease(anim);
	double inset = bottomInset(size);
	const double t = m_clock.elapsed() / 1000.0;
	if (g.kind == GraphicKind::NameBar || g.kind == GraphicKind::Verse) {
		// Stay above the subtitles, and the name bar above a verse, when they
		// are on screen together.
		auto subtitleTop = [&]() {
			double top = 0;
			for (const Graphic &o : m_graphics)
				if (o.kind == GraphicKind::Subtitle && o.anim > 0)
					top = std::max(top, ease(o.anim) * (70 * s + subtitleBoxHeight(o, W, s) + 22 * s));
			return top;
		};
		const double subTop = subtitleTop();
		const double verseBottom = std::max(92 * s, subTop);
		double bottom = verseBottom;
		if (g.kind == GraphicKind::NameBar) {
			bottom = std::max(132 * s, subTop);
			for (const Graphic &o : m_graphics)
				if (o.kind == GraphicKind::Verse && o.anim > 0)
					bottom = std::max(bottom, 132 * s + ease(o.anim) * (verseBottom + verseCardHeight(o, W, s) +
											     30 * s - 132 * s));
		}
		inset += bottom - (g.kind == GraphicKind::Verse ? 92 : 132) * s;
	}
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.setOpacity(e);
	// Vertical picture: TikTok, Reels and Shorts cover the bottom with their
	// own captions and buttons, so the bottom graphics sit higher.
	if (H > 1.5 * W && (g.kind == GraphicKind::NameBar || g.kind == GraphicKind::Verse ||
		      g.kind == GraphicKind::Subtitle || g.kind == GraphicKind::Ticker ||
		      ((g.kind == GraphicKind::Image || g.kind == GraphicKind::Text) && (g.place == "bg" || g.place == "bd" || g.place == "bc"))))
		p.translate(0, -0.13 * H);

	switch (g.kind) {
	case GraphicKind::NameBar: {
		p.translate(-(1 - e) * 80 * s, 0);
		const QFont nameF = font("Sora", 46 * s, QFont::Bold);
		const QFont roleF = font("DM Sans", 28 * s, QFont::Medium);
		const QString name = g.title.isEmpty() ? QString("Nom") : g.title;
		const double nw = QFontMetricsF(nameF).horizontalAdvance(name);
		const double pillH = 88 * s, icon = 66 * s, pad = 11 * s;
		const double x0 = 96 * s;
		const double roleH = g.text.isEmpty() ? 0 : 52 * s;
		const double pillY = H - 140 * s - inset - roleH - pillH;
		const QRectF pill(x0, pillY, pad + icon + 22 * s + nw + 40 * s, pillH);
		if (!g.text.isEmpty()) {
			const double rw = QFontMetricsF(roleF).horizontalAdvance(g.text);
			const QRectF role(x0 + 44 * s, pill.bottom() - 8 * s, rw + 52 * s, roleH + 8 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(kNightLight);
			p.drawRoundedRect(role, 22 * s, 22 * s);
			p.setPen(kSky);
			p.setFont(roleF);
			p.drawText(role.adjusted(26 * s, 8 * s, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, g.text);
		}
		p.setPen(Qt::NoPen);
		p.setBrush(kBlue);
		p.drawRoundedRect(pill, pillH / 2, pillH / 2);
		const QRectF circle(pill.left() + pad, pill.top() + pad, icon, icon);
		p.setBrush(Qt::white);
		p.drawEllipse(circle);
		if (!m_ribbon.isNull())
			p.drawPixmap(circle.adjusted(12 * s, 12 * s, -12 * s, -12 * s).toRect(), m_ribbon);
		p.setPen(Qt::white);
		p.setFont(nameF);
		p.drawText(QRectF(circle.right() + 22 * s, pill.top(), nw + 10 * s, pillH),
			   Qt::AlignLeft | Qt::AlignVCenter, name);
		sticker(p, QPointF(pill.right() - 36 * s, pill.top() - 4 * s), g.tag, kSky, kNight, s, -5);
		break;
	}
	case GraphicKind::Verse: {
		p.translate(0, (1 - e) * 50 * s);
		const double cw = std::min(1560 * s, W - 160 * s);
		const double padX = 64 * s;
		const QFont refF = font("Sora", 26 * s, QFont::DemiBold, 3 * s);
		const QString ref = g.title.toUpper();
		const double refH = ref.isEmpty() ? 0 : QFontMetricsF(refF).height() + 12 * s;
		const QFont textF =
			fitFont(g.text, "Sora", QFont::Light, 42 * s, 24 * s, QSizeF(cw - 2 * padX, 168 * s));
		const double th = wrapHeight(g.text, textF, cw - 2 * padX);
		const double ch = 44 * s + refH + th + 42 * s;
		const QRectF card((W - cw) / 2, H - 92 * s - inset - ch, cw, ch);
		p.setPen(Qt::NoPen);
		QColor bg = kNightLight;
		bg.setAlphaF(0.95);
		p.setBrush(bg);
		p.drawRoundedRect(card, 30 * s, 30 * s);
		p.setBrush(kBlue);
		p.drawRoundedRect(QRectF(card.left() + 28 * s, card.top() + 38 * s, 9 * s, ch - 76 * s), 4.5 * s,
				  4.5 * s);
		p.setPen(kSky);
		p.setFont(refF);
		p.drawText(QRectF(card.left() + padX, card.top() + 44 * s, cw - 2 * padX, refH),
			   Qt::AlignLeft | Qt::AlignTop, ref);
		p.setPen(Qt::white);
		drawWrapped(p, g.text, textF,
			    QRectF(card.left() + padX, card.top() + 44 * s + refH, cw - 2 * padX, th), false);
		sticker(p, QPointF(card.right() - 150 * s, card.top() - 2 * s), g.tag, kBlue, Qt::white, s, -4);
		break;
	}
	case GraphicKind::Subtitle: {
		if (g.text.isEmpty())
			break;
		const QFont f = font("DM Sans", 38 * s, QFont::Medium);
		const double maxW = W * 0.68;
		int lines = 1;
		double th = wrapHeight(g.text, f, maxW, &lines);
		double tw = lines > 1 ? maxW : QFontMetricsF(f).horizontalAdvance(g.text) + 2;
		const QString lang = g.tag.toUpper();
		const QFont langF = font("Sora", 18 * s, QFont::Bold, 1.5 * s);
		const double chipW = lang.isEmpty() ? 0 : QFontMetricsF(langF).horizontalAdvance(lang) + 22 * s;
		const double padX = 28 * s, padY = 16 * s, gap = lang.isEmpty() ? 0 : 16 * s;
		const double bw = padX + chipW + gap + tw + padX, bh = th + 2 * padY;
		const QRectF box((W - bw) / 2, H - 70 * s - inset - bh, bw, bh);
		p.setPen(Qt::NoPen);
		QColor bg = kNight;
		bg.setAlphaF(0.82);
		p.setBrush(bg);
		p.drawRoundedRect(box, 18 * s, 18 * s);
		if (!lang.isEmpty()) {
			const QRectF chip(box.left() + padX, box.top() + padY + (QFontMetricsF(f).lineSpacing() - 30 * s) / 2,
					  chipW, 30 * s);
			p.setBrush(kBlue);
			p.drawRoundedRect(chip, 15 * s, 15 * s);
			p.setPen(Qt::white);
			p.setFont(langF);
			p.drawText(chip, Qt::AlignCenter, lang);
		}
		p.setPen(Qt::white);
		drawWrapped(p, g.text, f, QRectF(box.left() + padX + chipW + gap, box.top() + padY, tw, th),
			    lines > 1);
		break;
	}
	case GraphicKind::Image: {
		const QPixmap img = logoFor(g.tag, QPixmap());
		if (img.isNull())
			break;
		const double ar = double(img.height()) / std::max(1, img.width());
		QRectF r;
		if (g.place == "plein") {
			// Made for the whole picture: fit it, centred, keeping its shape.
			double w = W, h = W * ar;
			if (h > H) {
				h = H;
				w = H / ar;
			}
			r = QRectF((W - w) / 2, (H - h) / 2, w, h);
		} else {
			const double m = 52 * s;
			const double w = W * std::clamp(g.size, 3, 100) / 100.0;
			const double h = w * ar;
			const bool left = g.place == "hg" || g.place == "bg";
			const bool right = g.place == "hd" || g.place == "bd";
			const bool top = g.place == "hg" || g.place == "hd";
			const bool middle = g.place == "centre";
			const double x = left ? m : right ? W - m - w : (W - w) / 2;
			const double y = top ? m : middle ? (H - h) / 2 : H - m - h - inset;
			r = QRectF(x, y, w, h);
		}
		// Fades in with a light zoom, like the other graphics.
		const QPointF c = r.center();
		p.translate(c);
		p.scale(0.96 + 0.04 * e, 0.96 + 0.04 * e);
		p.translate(-c);
		p.drawPixmap(r, img, QRectF(img.rect()));
		break;
	}
	case GraphicKind::Text: {
		if (g.text.trimmed().isEmpty())
			break;
		const bool pill = g.tag != "sans";
		// QTextLayout breaks lines only on the Unicode line separator.
		const QString txt = QString(g.text).replace('\n', QChar::LineSeparator);
		const QFont f = font("DM Sans", std::clamp(g.size, 14, 200) * s, QFont::DemiBold);
		const QFontMetricsF fm(f);
		const double m = 52 * s;
		const double maxW = W - 2 * m;
		const double padX = pill ? 0.7 * fm.height() : 0, padY = pill ? 0.32 * fm.height() : 0;
		// Natural width of the longest line, wrapped to the picture's width.
		double tw = 0;
		for (const QString &l : g.text.split('\n'))
			tw = std::max(tw, fm.horizontalAdvance(l));
		tw = std::min(tw + 2, maxW - 2 * padX);
		const double th = wrapHeight(txt, f, tw);
		const double w = tw + 2 * padX, h = th + 2 * padY;
		const QString pl = g.place == "plein" ? QString("centre") : g.place;
		const bool left = pl == "hg" || pl == "bg";
		const bool right = pl == "hd" || pl == "bd";
		const bool top = pl == "hg" || pl == "hd";
		const bool middle = pl == "centre";
		const double x = left ? m : right ? W - m - w : (W - w) / 2;
		const double y = top ? m : middle ? (H - h) / 2 : H - m - h - inset;
		const QRectF r(x, y, w, h);
		const QPointF c = r.center();
		p.translate(c);
		p.scale(0.94 + 0.06 * e, 0.94 + 0.06 * e);
		p.translate(-c);
		const QRectF tr(r.left() + padX, r.top() + padY, tw, th);
		if (pill) {
			QLinearGradient grad(r.topLeft(), r.bottomRight());
			grad.setColorAt(0, QColor(10, 14, 40, 235));
			grad.setColorAt(1, QColor(28, 52, 140, 235));
			p.setPen(Qt::NoPen);
			p.setBrush(grad);
			const double rad = std::min(h / 2, 0.9 * fm.height());
			p.drawRoundedRect(r, rad, rad);
		} else {
			p.setPen(QColor(0, 0, 0, 170));
			drawWrapped(p, txt, f, tr.translated(2 * s, 3 * s), !left && !right);
		}
		p.setPen(Qt::white);
		drawWrapped(p, txt, f, tr, !left && !right);
		break;
	}
	case GraphicKind::Logo: {
		const QPixmap logo = logoFor(g.tag, m_logo);
		if (logo.isNull())
			break;
		const double lh = 76 * s;
		const double lw = lh * logo.width() / std::max(1, logo.height());
		p.setOpacity(e * 0.95);
		p.drawPixmap(QRectF(W - 52 * s - lw, 48 * s, lw, lh), logo, QRectF(logo.rect()));
		break;
	}
	case GraphicKind::LiveTag: {
		const QString txt = (g.title.isEmpty() ? QString("En direct") : g.title).toUpper();
		const QFont f = font("Sora", 24 * s, QFont::Bold, 2 * s);
		const double h = 52 * s;
		const double w = 30 * s + 16 * s + 14 * s + QFontMetricsF(f).horizontalAdvance(txt) + 28 * s;
		const QPointF c(52 * s + w / 2, 52 * s + h / 2);
		p.translate(c);
		p.scale(0.85 + 0.15 * e, 0.85 + 0.15 * e);
		const QRectF r(-w / 2, -h / 2, w, h);
		p.setPen(Qt::NoPen);
		p.setBrush(kRed);
		p.drawRoundedRect(r, h / 2, h / 2);
		const double pulse = 0.55 + 0.45 * (0.5 + 0.5 * std::sin(t * 4.0));
		p.setOpacity(e * pulse);
		p.setBrush(Qt::white);
		p.drawEllipse(QPointF(r.left() + 30 * s, 0), 8 * s, 8 * s);
		p.setOpacity(e);
		p.setPen(Qt::white);
		p.setFont(f);
		p.drawText(QRectF(r.left() + 30 * s + 8 * s + 14 * s, r.top(), w, h), Qt::AlignLeft | Qt::AlignVCenter,
			   txt);
		break;
	}
	case GraphicKind::Ticker: {
		p.setOpacity(1);
		const double bh = 64 * s;
		const QRectF band(0, H - bh * e, W, bh);
		p.setPen(Qt::NoPen);
		p.setBrush(kBlue);
		p.drawRect(band);
		const QString label = (g.title.isEmpty() ? QString("Info") : g.title).toUpper();
		const QFont lf = font("Sora", 22 * s, QFont::Bold, 2 * s);
		const double lw = QFontMetricsF(lf).horizontalAdvance(label) + 44 * s;
		const QRectF chip(32 * s, band.top() + 12 * s, lw, bh - 24 * s);
		const QFont tf = font("DM Sans", 29 * s, QFont::Medium);
		const double textLeft = chip.right() + 24 * s;
		const QString txt = g.text + QStringLiteral("     •     ");
		const double tw = std::max(1.0, QFontMetricsF(tf).horizontalAdvance(txt));
		const double off = std::fmod(t * 130 * s, tw);
		p.save();
		p.setClipRect(QRectF(textLeft, band.top(), W - textLeft, bh));
		p.setPen(Qt::white);
		p.setFont(tf);
		for (double x = textLeft - off; x < W; x += tw)
			p.drawText(QRectF(x, band.top(), tw + 4, bh), Qt::AlignLeft | Qt::AlignVCenter, txt);
		p.restore();
		p.setBrush(kNight);
		p.drawRoundedRect(chip, chip.height() / 2, chip.height() / 2);
		p.setPen(Qt::white);
		p.setFont(lf);
		p.drawText(chip, Qt::AlignCenter, label);
		break;
	}
	}
	p.restore();
}

void Habillage::paintVerseFull(QPainter &p, const QSize &size, const Graphic *verse) const
{
	const double W = size.width(), H = size.height();
	const double s = H / 1080.0;
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.fillRect(QRectF(0, 0, W, H), kNight);
	if (!m_ribbon.isNull()) {
		p.setOpacity(0.07);
		const double rh = H * 1.1;
		const double rw = rh * m_ribbon.width() / std::max(1, m_ribbon.height());
		p.drawPixmap(QRectF(W - rw * 0.75, H * -0.05, rw, rh), m_ribbon, QRectF(m_ribbon.rect()));
		p.setOpacity(1);
	}
	if (verse && !verse->text.isEmpty()) {
		const double e = ease(verse->anim);
		p.setOpacity(e);
		const QFont refF = font("Sora", 40 * s, QFont::DemiBold, 5 * s);
		p.setPen(kSky);
		p.setFont(refF);
		p.drawText(QRectF(0, H * 0.14, W, 60 * s), Qt::AlignCenter, verse->title.toUpper());
		p.setBrush(kBlue);
		p.setPen(Qt::NoPen);
		p.drawRoundedRect(QRectF(W / 2 - 40 * s, H * 0.14 + 76 * s, 80 * s, 6 * s), 3 * s, 3 * s);
		const QSizeF box(W * 0.78, H * 0.56);
		const QFont tf = fitFont(verse->text, "Sora", QFont::Light, 84 * s, 30 * s, box);
		const double th = wrapHeight(verse->text, tf, box.width());
		p.setPen(Qt::white);
		drawWrapped(p, verse->text, tf,
			    QRectF((W - box.width()) / 2, H * 0.27 + (box.height() - th) / 2, box.width(), th), true);
	}
	if (!m_logo.isNull()) {
		p.setOpacity(verse ? 0.55 : 0.9);
		const double lh = (verse ? 54 : 120) * s;
		const double lw = lh * m_logo.width() / std::max(1, m_logo.height());
		const double y = verse ? H - 54 * s - lh : (H - lh) / 2;
		p.drawPixmap(QRectF((W - lw) / 2, y, lw, lh), m_logo, QRectF(m_logo.rect()));
	}
	p.restore();
}

bool Habillage::save(const QString &path) const
{
	QJsonArray list;
	for (const Graphic &g : m_graphics)
		list.append(QJsonObject{{"type", kindId(g.kind)},
					{"titre", g.title},
					{"texte", g.text},
					{"etiquette", g.tag},
					{"place", g.place},
					{"taille", g.size}});
	QJsonObject root{{"version", 1}, {"graphiques", list}, {"noteOrateur", m_note}};
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(root).toJson());
	return true;
}

bool Habillage::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
	m_graphics.clear();
	for (const QJsonValue &v : root["graphiques"].toArray()) {
		const QJsonObject o = v.toObject();
		Graphic g;
		g.kind = kindFromId(o["type"].toString());
		g.title = o["titre"].toString();
		g.text = o["texte"].toString();
		g.tag = o["etiquette"].toString();
		g.place = o["place"].toString(g.place);
		g.size = o["taille"].toInt(g.size);
		m_graphics.append(g);
	}
	m_note = root["noteOrateur"].toString();
	render();
	return true;
}
