#include "habillage.h"
#include "habillagestyles.h"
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

using namespace hdraw;

namespace {

constexpr int kAnimMs = 450;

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

// Height of the verse graphic, to keep the name bar above it.
double verseCardHeight(const Graphic &g, double W, double s)
{
	return hstyle::paintVerseLower(nullptr, g.style, g, W, 0, s).height();
}

// How long a graphic takes to come in or go out.
float animDuration(const Graphic &g)
{
	const int own = g.onAir ? g.perso.msIn : g.perso.msOut;
	if (own > 0)
		return float(own);
	if (g.kind != GraphicKind::Verse && g.kind != GraphicKind::NameBar)
		return float(kAnimMs);
	QString id = g.onAir ? g.animIn : g.animOut;
	if (id.isEmpty() && g.kind == GraphicKind::Verse)
		id = hstyle::composedAnim(g.style, g.onAir);
	const int ms = hstyle::animMs(id, kAnimMs);
	// Room for the parts to arrive one after the other (and leave in turn).
	const bool staged = g.kind == GraphicKind::Verse && hstyle::isComposed(g.style);
	return float(std::max(ms, g.onAir ? (staged ? 1500 : 1000) : (staged ? 1000 : 700)));
}

} // namespace

int Habillage::animMsFor(const Graphic &g, bool entering)
{
	Graphic c = g;
	c.onAir = entering;
	return int(animDuration(c));
}

Habillage::Habillage(uint32_t width, uint32_t height, QObject *parent)
	: QObject(parent), m_w(width), m_h(height)
{
	m_logo = QPixmap(":/images/logo_bleu_texteblanc_capsule.png");
	m_ribbon = QPixmap(":/images/icone_principale_ruban.png");
	m_logoBlue = QPixmap(":/images/logo_bleu.png");
	m_frame = QImage(int(m_w), int(m_h), QImage::Format_ARGB32_Premultiplied);
	m_frame.fill(Qt::transparent);
	m_spare = QImage(m_frame.size(), QImage::Format_ARGB32_Premultiplied);
	// A 9:16 picture left unpainted while no window showed it: paint it once
	// a window shows it again, even if nothing moves.
	m_staleCheck.setInterval(300);
	connect(&m_staleCheck, &QTimer::timeout, this, [this] {
		for (const Shape &sh : m_shapes)
			if (sh.stale && overlay_source::drawnRecently(sh.source, 400)) {
				render();
				return;
			}
	});
	m_staleCheck.start();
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
	cur.style = g.style;
	cur.animIn = g.animIn;
	cur.animOut = g.animOut;
	cur.textIn = g.textIn;
	cur.textOut = g.textOut;
	cur.perso = g.perso;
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
	const float dt = float(now - m_lastTick);
	m_lastTick = now;
	bool moving = false, alive = false;
	for (Graphic &g : m_graphics) {
		const float target = g.onAir ? 1.f : 0.f;
		if (g.anim != target) {
			const float step = dt / std::max(1.f, animDuration(g));
			g.anim = g.onAir ? std::min(1.f, g.anim + step) : std::max(0.f, g.anim - step);
			moving = true;
		}
		// The ticker scrolls and the live dot pulses: keep drawing them.
		if (g.anim > 0 && (g.kind == GraphicKind::Ticker || g.kind == GraphicKind::LiveTag))
			alive = true;
		// So do the verse designs whose decorations keep moving.
		if (g.anim > 0 && g.kind == GraphicKind::Verse && hstyle::verseDesignMoves(g.style))
			alive = true;
		// And video banners or video backgrounds.
		if (g.anim > 0 && ((g.kind == GraphicKind::Image && hdraw::isVideoFile(g.tag)) || g.perso.fond == "video"))
			alive = true;
	}
	render();
	if (!moving && !alive)
		m_timer.stop();
}

// The picture handed to the engine is shared, not copied: paint the next one
// in the other buffer, so the one being uploaded is never written to (writing
// to it would make Qt copy its 33 MB in 4K).
static void nextBuffer(QImage &cur, QImage &spare)
{
	std::swap(cur, spare);
	if (cur.isNull() || !cur.isDetached() || cur.size() != spare.size())
		cur = QImage(spare.size(), QImage::Format_ARGB32_Premultiplied);
}

void Habillage::render()
{
	nextBuffer(m_frame, m_spare);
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
		// Off and in no open window: not painted (half the work in 4K). It is
		// painted again as soon as a window shows it (see m_staleCheck).
		if (!sh.active && !overlay_source::drawnRecently(sh.source, 1000)) {
			sh.stale = true;
			continue;
		}
		sh.stale = false;
		nextBuffer(sh.frame, sh.spare);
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
	sh.spare = QImage(size, QImage::Format_ARGB32_Premultiplied);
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
		if (g.kind == GraphicKind::Ticker && !hstyle::tickerOnTop(g.style))
			inset = std::max(inset, ease(g.anim) * float(hstyle::tickerHeight(
								  g.style, std::min(size.width(), size.height()) / 1080.0)));
	return inset;
}

float Habillage::topInset(const QSize &size) const
{
	float inset = 0;
	for (const Graphic &g : m_graphics)
		if (g.kind == GraphicKind::Ticker && hstyle::tickerOnTop(g.style))
			inset = std::max(inset, ease(g.anim) * float(hstyle::tickerHeight(
								  g.style, std::min(size.width(), size.height()) / 1080.0)));
	return inset;
}

int Habillage::nextVerse() const
{
	QVector<int> verses;
	for (int i = 0; i < m_graphics.size(); ++i)
		if (m_graphics[i].kind == GraphicKind::Verse)
			verses << i;
	if (verses.isEmpty())
		return -1;
	const int cur = verses.indexOf(onAirOfKind(GraphicKind::Verse));
	const int next = cur + 1;
	return next < verses.size() ? verses[next] : -1;
}

void Habillage::setScreenLook(const QString &id)
{
	if (id == m_screenLook)
		return;
	m_screenLook = id;
	emit changed();
	emit looksChanged();
}

void Habillage::setReturnLook(const QString &id)
{
	if (id == m_returnLook)
		return;
	m_returnLook = id;
	emit changed();
	emit looksChanged();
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
	const double anim01 = anim;
	double inset = bottomInset(size);
	const double top = topInset(size);
	const double t = m_fixedClock >= 0 ? m_fixedClock : m_clock.elapsed() / 1000.0;
	hdraw::setClock(t);
	const hdraw::PersoScope persoScope(&g.perso);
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
	// The team's own place and size (« Personnaliser »).
	if (g.perso.dx || g.perso.dy)
		p.translate(g.perso.dx * s, g.perso.dy * s);
	if ((g.perso.echelle != 100 && g.perso.echelle > 0) || g.perso.angle != 0) {
		// Grows, shrinks and turns around its own middle (roughly: the bottom
		// graphics around the lower part of the picture).
		const bool low = g.kind == GraphicKind::NameBar || g.kind == GraphicKind::Verse ||
				 g.kind == GraphicKind::Subtitle ||
				 (g.kind == GraphicKind::Ticker && !hstyle::tickerOnTop(g.style));
		const QPointF c(W / 2, low ? H - 230 * s : (g.kind == GraphicKind::Ticker ? 30 * s : H / 2));
		const double k = g.perso.echelle > 0 ? g.perso.echelle / 100.0 : 1.0;
		p.translate(c);
		p.rotate(g.perso.angle);
		p.scale(k, k);
		p.translate(-c);
	}
	// Vertical picture: TikTok, Reels and Shorts cover the bottom with their
	// own captions and buttons, so the bottom graphics sit higher.
	if (H > 1.5 * W && (g.kind == GraphicKind::NameBar || g.kind == GraphicKind::Verse ||
		      g.kind == GraphicKind::Subtitle || (g.kind == GraphicKind::Ticker && !hstyle::tickerOnTop(g.style)) ||
		      ((g.kind == GraphicKind::Image || g.kind == GraphicKind::Text) && (g.place == "bg" || g.place == "bd" || g.place == "bc"))))
		p.translate(0, -0.13 * H);

	switch (g.kind) {
	case GraphicKind::NameBar:
	case GraphicKind::Verse: {
		const bool verse = g.kind == GraphicKind::Verse;
		auto draw = [&](QPainter *q, const hdraw::Reveal &rv) {
			return verse ? hstyle::paintVerseLower(q, g.style, g, W, H - 92 * s - inset, s, rv)
				     : hstyle::paintName(q, g.style, g, W, H, s, inset, m_ribbon);
		};
		const QRectF box = draw(nullptr, hdraw::Reveal());
		QString animId = g.onAir || anim01 >= 1 ? g.animIn : g.animOut;
		if (animId.isEmpty() && verse) // the design's own entrance and exit
			animId = hstyle::composedAnim(g.style, g.onAir || anim01 >= 1);
		p.setOpacity(1);
		hstyle::AnimState st = hstyle::applyAnim(p, animId, anim01, box, QSizeF(W, H), s);
		hdraw::setPhase(anim01);
		// The text has its own entrance and exit, after its card coming in
		// and before it going out (unless the animation already writes it).
		{
			const bool entering = g.onAir || anim01 >= 1;
			const double from = verse && hstyle::isComposed(g.style) ? 0.45 : 0.4;
			const double prog = std::clamp((double(anim01) - from) / (1 - from), 0.0, 1.0);
			hdraw::setTextMotion(entering ? g.textIn : g.textOut, prog, entering);
		}
		if (st.ghost > 0) { // a light trail behind a fast move
			for (int k = 2; k >= 1; --k) {
				p.save();
				p.translate(-st.ghost * k * 0.5, 0);
				p.setOpacity(st.opacity * 0.18 * (3 - k));
				draw(&p, st.reveal);
				p.restore();
			}
		}
		p.setOpacity(st.opacity);
		draw(&p, st.reveal);
		p.setOpacity(1);
		hstyle::drawAnimOverlay(p, st, box, s);
		hdraw::setPhase(1);
		hdraw::clearTextMotion();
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
		// A video banner plays in a loop; pictures are drawn as they are.
		const QPixmap img = hdraw::isVideoFile(g.tag)
					    ? QPixmap::fromImage(hdraw::videoFrame(g.tag, int(W), int(H)))
					    : logoFor(g.tag, QPixmap());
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
		// On the white pill, the StudioSpace logo in blue (its white letters would vanish).
		const QPixmap logo = logoFor(g.tag, g.style == "pastille" ? m_logoBlue : m_logo);
		const bool bottom = g.style == "bd" || g.style == "bg";
		if (!bottom && g.style != "filigrane" && g.style != "grand")
			p.translate(0, top);
		hstyle::paintLogo(p, g.style, logo, m_ribbon, W, H, s, e, inset, t);
		break;
	}
	case GraphicKind::LiveTag: {
		p.translate(0, top);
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
	case GraphicKind::Ticker:
		hstyle::paintTicker(p, g.style, g, W, H, s, e, t);
		break;
	}
	p.restore();
}

void Habillage::paintVerseFull(QPainter &p, const QSize &size, const Graphic *verse) const
{
	hstyle::paintScreen(p, size, m_screenLook, verse, verse ? double(verse->anim) : 0, m_logo, m_ribbon);
}

QJsonObject Habillage::graphicToJson(const Graphic &g)
{
	QJsonObject o{{"type", kindId(g.kind)}, {"titre", g.title}, {"texte", g.text}, {"etiquette", g.tag},
		      {"place", g.place}, {"taille", g.size}, {"style", g.style}, {"entree", g.animIn},
		      {"sortie", g.animOut}};
	if (!g.textIn.isEmpty())
		o["texteEntree"] = g.textIn;
	if (!g.textOut.isEmpty())
		o["texteSortie"] = g.textOut;
	if (!g.perso.isEmpty())
		o["perso"] = g.perso.toJson();
	return o;
}

Graphic Habillage::graphicFromJson(const QJsonObject &o)
{
	Graphic g;
	g.kind = kindFromId(o["type"].toString());
	g.title = o["titre"].toString();
	g.text = o["texte"].toString();
	g.tag = o["etiquette"].toString();
	g.place = o["place"].toString(g.place);
	g.size = o["taille"].toInt(g.size);
	g.style = o["style"].toString();
	g.animIn = o["entree"].toString();
	g.animOut = o["sortie"].toString();
	g.perso = Perso::fromJson(o["perso"].toObject());
	g.textIn = o["texteEntree"].toString();
	g.textOut = o["texteSortie"].toString();
	return g;
}

static QString myTemplatesFile() { return appsettings::folder() + "/mes_modeles.json"; }

QVector<QPair<QString, Graphic>> Habillage::myTemplates()
{
	QVector<QPair<QString, Graphic>> out;
	QFile f(myTemplatesFile());
	if (!f.open(QIODevice::ReadOnly))
		return out;
	for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object()["modeles"].toArray()) {
		const QJsonObject o = v.toObject();
		out.push_back({o["nom"].toString(), graphicFromJson(o["graphique"].toObject())});
	}
	return out;
}

static void writeTemplates(const QVector<QPair<QString, Graphic>> &list)
{
	QJsonArray arr;
	for (const auto &t : list)
		arr.append(QJsonObject{{"nom", t.first}, {"graphique", Habillage::graphicToJson(t.second)}});
	QFile f(myTemplatesFile());
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(QJsonObject{{"version", 1}, {"modeles", arr}}).toJson());
}

void Habillage::saveTemplate(const QString &name, const Graphic &g)
{
	auto list = myTemplates();
	Graphic plain = g;
	plain.onAir = false;
	plain.anim = 0;
	for (auto &t : list)
		if (t.first == name) { // same name: replaced
			t.second = plain;
			writeTemplates(list);
			return;
		}
	list.push_back({name, plain});
	writeTemplates(list);
}

void Habillage::removeTemplate(const QString &name)
{
	auto list = myTemplates();
	for (int i = int(list.size()) - 1; i >= 0; --i)
		if (list[i].first == name)
			list.removeAt(i);
	writeTemplates(list);
}

bool Habillage::save(const QString &path) const
{
	QJsonArray list;
	for (const Graphic &g : m_graphics) {
		const QJsonObject o = graphicToJson(g);
		list.append(o);
	}
	QJsonObject root{{"version", 1},
			 {"graphiques", list},
			 {"noteOrateur", m_note},
			 {"modeleSalle", m_screenLook},
			 {"modeleRetour", m_returnLook}};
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
		const Graphic g = graphicFromJson(v.toObject());
		m_graphics.append(g);
	}
	m_note = root["noteOrateur"].toString();
	m_screenLook = root["modeleSalle"].toString();
	m_returnLook = root["modeleRetour"].toString();
	render();
	return true;
}
