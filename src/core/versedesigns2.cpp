// 50 more verse designs, composed from a shape, a way of showing the
// reference, a surface and a decoration. Every colour comes from the team's
// colours (Personnaliser), and the text colour is chosen against the surface
// it sits on, so the verse stays readable from far away whatever colours are
// picked.
#include "habillagestyles.h"
#include "ui/i18n.h"
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

using namespace hdraw;

namespace {

constexpr double kPi = 3.14159265358979323846;

enum class Shape { Card, Pill, Cut, Slant, Band, Bubble, Tab, Plaque, Ribbon, Ticket, Arc, Wave, Bracket, Soft };
enum class Head { Chip, Inline, Side, Medal, Underline, TopBar, Vertical, Flag, BigRef };
enum class Surf { Deep, Accent, Light, Glass, Sunset, Night };
enum class Deco { None, Shine, Dots, Sparkles, Stripes, Glow, Ring, Loop, Waves, Bars, Orbs, Confetti, Tracer, Quotes, Lines, Halo };

struct Spec {
	const char *id, *label;
	Shape shape;
	Head head;
	Surf surf;
	Deco deco;
	double radius; // corner radius at 1080
	const char *in, *out;
};

const QVector<Spec> &specs()
{
	static const QVector<Spec> list = {
		{"nuit_puce", "Nuit et puce bleue", Shape::Card, Head::Chip, Surf::Deep, Deco::Shine, 26, "bas", "fondu"},
		{"gelule", "Gélule pleine", Shape::Pill, Head::Inline, Surf::Deep, Deco::Glow, 0, "etirement", "fondu"},
		{"chanfrein", "Coins taillés", Shape::Cut, Head::TopBar, Surf::Deep, Deco::Lines, 0, "balayage", "balayage_inverse"},
		{"elan", "Élan incliné", Shape::Slant, Head::Side, Surf::Deep, Deco::Stripes, 0, "gauche", "droite"},
		{"bandeau_plein", "Bandeau pleine largeur", Shape::Band, Head::Side, Surf::Deep, Deco::Tracer, 0, "volet_bas", "volet_bas"},
		{"parole", "Bulle qui parle", Shape::Bubble, Head::Inline, Surf::Accent, Deco::Sparkles, 34, "sticker", "zoom"},
		{"onglet", "Onglet de classeur", Shape::Tab, Head::Inline, Surf::Deep, Deco::Dots, 22, "depliage", "fondu"},
		{"plaque", "Plaque gravée", Shape::Plaque, Head::Underline, Surf::Night, Deco::None, 18, "fondu", "fondu"},
		{"ruban_plie", "Ruban plié", Shape::Ribbon, Head::Chip, Surf::Accent, Deco::Shine, 6, "rideau", "rideau"},
		{"billet", "Billet perforé", Shape::Ticket, Head::Side, Surf::Light, Deco::None, 20, "bascule", "fondu"},
		{"arche", "Arche douce", Shape::Arc, Head::Medal, Surf::Deep, Deco::Ring, 24, "ascension", "fondu"},
		{"houle", "Houle", Shape::Wave, Head::Inline, Surf::Deep, Deco::Waves, 20, "bas", "bas"},
		{"crochets", "Crochets de cadrage", Shape::Bracket, Head::Inline, Surf::Glass, Deco::Tracer, 0, "iris", "fondu"},
		{"coussin", "Coussin moelleux", Shape::Soft, Head::Chip, Surf::Light, Deco::Orbs, 40, "respiration", "fondu"},
		{"medaille_bleue", "Médaille bleue", Shape::Card, Head::Medal, Surf::Deep, Deco::Halo, 30, "zoom", "recul"},
		{"colonne", "Référence en colonne", Shape::Card, Head::Vertical, Surf::Deep, Deco::Bars, 20, "gauche", "fondu"},
		{"fanion", "Fanion penché", Shape::Card, Head::Flag, Surf::Deep, Deco::Confetti, 28, "chute", "fondu"},
		{"grand_titre", "Grand titre au-dessus", Shape::Card, Head::BigRef, Surf::Light, Deco::None, 26, "reference", "fondu"},
		{"coucher", "Coucher de soleil", Shape::Card, Head::Chip, Surf::Sunset, Deco::Sparkles, 30, "eclat", "fondu"},
		{"verre_fume", "Verre fumé", Shape::Card, Head::Inline, Surf::Glass, Deco::Orbs, 32, "fondu", "fondu"},
		{"gelule_lumineuse", "Gélule lumineuse", Shape::Pill, Head::Medal, Surf::Light, Deco::Shine, 0, "elastique", "droite"},
		{"lame", "Lame", Shape::Slant, Head::TopBar, Surf::Accent, Deco::Lines, 0, "diagonale", "diagonale"},
		{"bandeau_clair", "Bandeau clair", Shape::Band, Head::Inline, Surf::Light, Deco::Bars, 0, "volet_bas", "fondu"},
		{"citation", "Grande citation", Shape::Card, Head::Underline, Surf::Deep, Deco::Quotes, 30, "lignes", "fondu"},
		{"double_ruban", "Double ruban", Shape::Ribbon, Head::Side, Surf::Deep, Deco::Loop, 6, "ruban", "fondu"},
		{"ticket_soir", "Ticket du soir", Shape::Ticket, Head::Inline, Surf::Deep, Deco::Sparkles, 20, "sticker", "fondu"},
		{"marche", "Marche découpée", Shape::Cut, Head::Chip, Surf::Accent, Deco::Dots, 0, "rebond", "fondu"},
		{"bulle_nuit", "Bulle de nuit", Shape::Bubble, Head::Flag, Surf::Deep, Deco::Glow, 34, "zoom", "fondu"},
		{"cadre_or", "Cadre lumineux", Shape::Plaque, Head::Chip, Surf::Deep, Deco::Tracer, 24, "fondu", "fondu"},
		{"arche_claire", "Arche claire", Shape::Arc, Head::Inline, Surf::Light, Deco::Halo, 24, "ascension", "fondu"},
		{"vague_soleil", "Vague soleil", Shape::Wave, Head::Chip, Surf::Sunset, Deco::Waves, 20, "bas", "fondu"},
		{"onglet_couleur", "Onglet couleur", Shape::Tab, Head::Inline, Surf::Accent, Deco::Shine, 22, "depliage", "fondu"},
		{"coussin_nuit", "Coussin de nuit", Shape::Soft, Head::Medal, Surf::Deep, Deco::Orbs, 44, "respiration", "fondu"},
		{"colonne_claire", "Colonne claire", Shape::Card, Head::Vertical, Surf::Light, Deco::Lines, 22, "balayage", "fondu"},
		{"pastille_rouge", "Pastille rouge", Shape::Pill, Head::Flag, Surf::Deep, Deco::Confetti, 0, "sticker", "fondu"},
		{"geant_nuit", "Grand titre de nuit", Shape::Card, Head::BigRef, Surf::Deep, Deco::Sparkles, 26, "reference", "fondu"},
		{"barre_haute", "Barre du haut", Shape::Card, Head::TopBar, Surf::Night, Deco::Stripes, 16, "rideau", "fondu"},
		{"bandeau_couleur", "Bandeau couleur", Shape::Band, Head::Medal, Surf::Accent, Deco::Waves, 0, "volet_bas", "volet_bas"},
		{"crochets_clairs", "Crochets sur voile", Shape::Bracket, Head::Underline, Surf::Glass, Deco::None, 0, "fondu", "fondu"},
		{"lame_nuit", "Lame de nuit", Shape::Slant, Head::Chip, Surf::Deep, Deco::Glow, 0, "traine", "fondu"},
		{"anneau", "Anneau tournant", Shape::Card, Head::Medal, Surf::Night, Deco::Ring, 34, "rotation", "fondu"},
		{"carte_soleil", "Carte soleil", Shape::Card, Head::Side, Surf::Sunset, Deco::Shine, 28, "droite", "gauche"},
		{"poinçon", "Poinçon clair", Shape::Ticket, Head::Chip, Surf::Light, Deco::Dots, 20, "bascule", "fondu"},
		{"plaque_couleur", "Plaque couleur", Shape::Plaque, Head::Inline, Surf::Accent, Deco::Lines, 18, "zoom", "fondu"},
		{"bulle_claire", "Bulle claire", Shape::Bubble, Head::Chip, Surf::Light, Deco::None, 34, "sticker", "fondu"},
		{"ruban_clair", "Ruban clair", Shape::Ribbon, Head::Underline, Surf::Light, Deco::Loop, 6, "rideau", "fondu"},
		{"houle_nuit", "Houle de nuit", Shape::Wave, Head::Side, Surf::Night, Deco::Waves, 20, "bas", "fondu"},
		{"citation_claire", "Citation claire", Shape::Soft, Head::Underline, Surf::Light, Deco::Quotes, 40, "mots", "fondu"},
		{"equaliseur", "Égaliseur", Shape::Pill, Head::Chip, Surf::Deep, Deco::Bars, 0, "etirement", "fondu"},
		{"arche_soleil", "Arche soleil", Shape::Arc, Head::Flag, Surf::Sunset, Deco::Confetti, 24, "chute", "fondu"},
	};
	return list;
}

const Spec *findSpec(const QString &id)
{
	for (const Spec &sp : specs())
		if (id == QString::fromUtf8(sp.id))
			return &sp;
	return nullptr;
}

bool moves(Deco d)
{
	switch (d) {
	case Deco::None:
	case Deco::Dots:
	case Deco::Quotes:
	case Deco::Lines:
		return false;
	default:
		return true;
	}
}

QColor mix(const QColor &a, const QColor &b, double k)
{
	return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * k, a.greenF() + (b.greenF() - a.greenF()) * k,
				a.blueF() + (b.blueF() - a.blueF()) * k, a.alphaF() + (b.alphaF() - a.alphaF()) * k);
}

QColor withA(QColor c, double a)
{
	c.setAlphaF(std::clamp(a, 0.0, 1.0));
	return c;
}

double lum(const QColor &c)
{
	auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
	return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
}

double contrast(const QColor &a, const QColor &b)
{
	const double la = lum(a), lb = lum(b);
	return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

const QColor kInk("#0B1030");
bool g_roomScreen = false;

// Text colour on a surface: the team's choice if it reads well (4.5:1, the
// level asked for body text), otherwise white or ink, whichever reads best.
QColor readable(const QColor &surface, const QColor &wanted)
{
	if (wanted.isValid() && contrast(wanted, surface) >= 4.5)
		return wanted;
	return contrast(Qt::white, surface) >= contrast(kInk, surface) ? QColor(Qt::white) : kInk;
}

struct Pal {
	QColor f1, f2, a, a2, l;
};

Pal pal()
{
	Pal p;
	p.f1 = pick(Role::Fill, kNight);
	p.f2 = pick(Role::Fill2, mix(p.f1, pick(Role::Accent, kBlue), 0.55));
	p.a = pick(Role::Accent, kBlue);
	p.a2 = pick(Role::Accent2, kRed);
	p.l = pick(Role::Light, kSky);
	return p;
}

// The two ends of the surface gradient, opaque.
void surfaceColors(Surf sf, const Pal &P, QColor &c0, QColor &c1)
{
	switch (sf) {
	case Surf::Deep: c0 = P.f1; c1 = P.f2; break;
	case Surf::Accent: c0 = P.a; c1 = mix(P.a, P.f1, 0.45); break;
	case Surf::Light: c0 = QColor(Qt::white); c1 = mix(QColor(Qt::white), P.l, 0.35); break;
	case Surf::Glass: c0 = mix(P.f1, Qt::black, 0.2); c1 = P.f1; break;
	case Surf::Sunset: c0 = mix(P.a, P.f1, 0.15); c1 = mix(P.a2, P.f1, 0.2); break;
	case Surf::Night: c0 = mix(P.f1, Qt::black, 0.15); c1 = mix(P.f1, P.a, 0.22); break;
	}
}

QPainterPath roundedPath(const QRectF &r, double rad)
{
	QPainterPath p;
	p.addRoundedRect(r, rad, rad);
	return p;
}

QPainterPath shapePath(Shape sh, const QRectF &r, double rad, double s, double t)
{
	QPainterPath p;
	switch (sh) {
	case Shape::Pill:
		return roundedPath(r, r.height() / 2);
	case Shape::Cut: {
		const double c = 38 * s;
		p.moveTo(r.left() + c, r.top());
		p.lineTo(r.right(), r.top());
		p.lineTo(r.right(), r.bottom() - c);
		p.lineTo(r.right() - c, r.bottom());
		p.lineTo(r.left(), r.bottom());
		p.lineTo(r.left(), r.top() + c);
		p.closeSubpath();
		return p;
	}
	case Shape::Slant: {
		const double k = 44 * s;
		p.moveTo(r.left() + k, r.top());
		p.lineTo(r.right(), r.top());
		p.lineTo(r.right() - k, r.bottom());
		p.lineTo(r.left(), r.bottom());
		p.closeSubpath();
		return p;
	}
	case Shape::Band:
		p.addRect(r);
		return p;
	case Shape::Bubble: {
		p = roundedPath(r, rad * s);
		QPainterPath tail;
		tail.moveTo(r.left() + 70 * s, r.bottom() - 2 * s);
		tail.lineTo(r.left() + 76 * s, r.bottom() + 34 * s);
		tail.lineTo(r.left() + 124 * s, r.bottom() - 2 * s);
		tail.closeSubpath();
		return p.united(tail);
	}
	case Shape::Arc: {
		const double rr = rad * s, bulge = 26 * s;
		p.moveTo(r.left(), r.top() + bulge + rr);
		p.quadTo(r.left(), r.top() + bulge, r.left() + rr, r.top() + bulge);
		p.cubicTo(r.left() + r.width() * 0.3, r.top() - bulge * 0.4, r.left() + r.width() * 0.7, r.top() - bulge * 0.4,
			  r.right() - rr, r.top() + bulge);
		p.quadTo(r.right(), r.top() + bulge, r.right(), r.top() + bulge + rr);
		p.lineTo(r.right(), r.bottom() - rr);
		p.quadTo(r.right(), r.bottom(), r.right() - rr, r.bottom());
		p.lineTo(r.left() + rr, r.bottom());
		p.quadTo(r.left(), r.bottom(), r.left(), r.bottom() - rr);
		p.closeSubpath();
		return p;
	}
	case Shape::Wave: {
		const double rr = rad * s, amp = 9 * s;
		p.moveTo(r.left(), r.top() + rr);
		const int n = 48;
		for (int i = 0; i <= n; ++i) {
			const double x = r.left() + r.width() * i / n;
			const double y = r.top() + amp * std::sin(i * 2 * kPi / n * 3 + t * 1.4) + amp;
			if (i == 0)
				p.lineTo(x, y);
			else
				p.lineTo(x, y);
		}
		p.lineTo(r.right(), r.bottom() - rr);
		p.quadTo(r.right(), r.bottom(), r.right() - rr, r.bottom());
		p.lineTo(r.left() + rr, r.bottom());
		p.quadTo(r.left(), r.bottom(), r.left(), r.bottom() - rr);
		p.closeSubpath();
		return p;
	}
	case Shape::Ticket: {
		p = roundedPath(r, rad * s);
		QPainterPath holes;
		const double hr = 20 * s;
		holes.addEllipse(QPointF(r.left(), r.center().y()), hr, hr);
		holes.addEllipse(QPointF(r.right(), r.center().y()), hr, hr);
		return p.subtracted(holes);
	}
	case Shape::Soft:
		return roundedPath(r, std::min(rad * s, r.height() / 2.2));
	case Shape::Bracket:
		return roundedPath(r, 10 * s);
	default:
		return roundedPath(r, rad * s);
	}
}

void softShadow(QPainter &p, const QPainterPath &path, double s)
{
	p.save();
	p.translate(0, 10 * s);
	p.setBrush(Qt::NoBrush);
	for (int i = 4; i >= 1; --i) {
		p.setPen(QPen(QColor(0, 0, 0, 18), i * 9 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(path);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 60));
	p.drawPath(path);
	p.restore();
}

void star(QPainter &p, const QPointF &c, double r, const QColor &col, double rot)
{
	QPainterPath path;
	for (int i = 0; i < 8; ++i) {
		const double a = rot + i * kPi / 4;
		const double rr = (i % 2 == 0) ? r : r * 0.3;
		const QPointF pt = c + QPointF(std::cos(a) * rr, std::sin(a) * rr);
		if (i == 0)
			path.moveTo(pt);
		else
			path.lineTo(pt);
	}
	path.closeSubpath();
	p.setPen(Qt::NoPen);
	p.setBrush(col);
	p.drawPath(path);
}

QPointF pointOnPath(const QPainterPath &path, double k)
{
	k = k - std::floor(k);
	return path.pointAtPercent(k);
}

} // namespace

namespace hstyle {

QVector<Choice> composedDesigns()
{
	QVector<Choice> out;
	for (const Spec &sp : specs())
		out.append({QString::fromUtf8(sp.id), T(sp.label)});
	return out;
}

bool isComposed(const QString &id) { return findSpec(id) != nullptr; }
void setComposedOnRoomScreen(bool on) { g_roomScreen = on; }

bool composedMoves(const QString &id)
{
	const Spec *sp = findSpec(id);
	return sp && (moves(sp->deco) || sp->shape == Shape::Wave);
}

QString composedAnim(const QString &id, bool in)
{
	const Spec *sp = findSpec(id);
	if (!sp)
		return QString();
	return QString::fromUtf8(in ? sp->in : sp->out);
}

QRectF paintComposed(QPainter *pp, const QString &id, const Graphic &g, double W, double bottom, double s,
		     const Reveal &rv)
{
	const Spec *spp = findSpec(id);
	if (!spp)
		return QRectF();
	const Spec &sp = *spp;
	const double t = hdraw::clock();
	const Pal P = pal();
	QColor c0, c1;
	surfaceColors(sp.surf, P, c0, c1);
	const QColor mid = mix(c0, c1, 0.5);
	const QColor textCol = readable(mid, pick(Role::Text, QColor()));
	const bool lightSurf = lum(mid) > 0.4;
	// Reference colour: the accent if it reads on the surface, else the text colour.
	const QColor refWanted = pick(Role::Ref, lightSurf ? P.a : P.l);
	const QColor refCol = contrast(refWanted, mid) >= 3 ? refWanted : textCol;
	const QString ref = g.title.toUpper();

	const bool band = sp.shape == Shape::Band;
	// Where it sits: the designs alternate wide, left, centred and right, so
	// two neighbours in the list never look alike.
	const int index = int(spp - specs().data());
	enum { Wide, Left, Center, Right } lay = Wide;
	if (!band && !g_roomScreen) {
		switch (index % 5) {
		case 1: lay = (sp.head == Head::Side || sp.head == Head::Medal) ? Wide : Left; break;
		case 2:
			lay = (sp.head == Head::Inline || sp.head == Head::Underline || sp.head == Head::Chip ||
			       sp.head == Head::TopBar || sp.head == Head::BigRef || sp.head == Head::Flag)
				      ? Center
				      : Wide;
			break;
		case 3: lay = (sp.head == Head::Side || sp.head == Head::Medal) ? Wide : Right; break;
		default: break;
		}
	}
	const bool centred = lay == Center;
	const bool backCard = !band && index % 3 == 1 && sp.surf != Surf::Glass;
	double cw = band ? W : std::min(1480 * s, W - 220 * s);
	if (lay == Left || lay == Right)
		cw = std::min(1200 * s, W - 220 * s);
	else if (lay == Center)
		cw = std::min(1320 * s, W - 220 * s);
	const double x0 = band ? 0 : lay == Left ? 110 * s : lay == Right ? W - 110 * s - cw : (W - cw) / 2;
	const double inner0 = band ? std::max(80 * s, (W - 1560 * s) / 2) : x0; // where the content starts
	const double innerW = band ? W - 2 * inner0 : cw;

	// Room the reference takes.
	const QFont refF = font("Sora", 24 * s, QFont::Bold, 3 * s);
	const double refLineH = QFontMetricsF(refF).height();
	double leftReserve = 0, topReserve = 0, aboveBox = 0;
	const double padX = (sp.shape == Shape::Pill ? 78 : 58) * s;
	const double padY = 40 * s;
	switch (sp.head) {
	case Head::Side: leftReserve = 300 * s; break;
	case Head::Medal: leftReserve = 150 * s; break;
	case Head::Vertical: leftReserve = 70 * s; break;
	case Head::Inline: topReserve = refLineH + 10 * s; break;
	case Head::Underline: topReserve = refLineH + 22 * s; break;
	case Head::TopBar: topReserve = 54 * s + 12 * s; break;
	case Head::BigRef: aboveBox = 96 * s; break;
	case Head::Chip:
	case Head::Flag: topReserve = 8 * s; break;
	}
	if (sp.shape == Shape::Tab)
		topReserve = std::max(topReserve, 6 * s);
	if (sp.shape == Shape::Arc || sp.shape == Shape::Wave)
		topReserve += 18 * s;
	double tw = innerW - 2 * padX - leftReserve;
	if (sp.deco == Deco::Quotes)
		tw -= 40 * s;
	// Body text: never under 30 px on a 1080 picture, so it reads from the back of the room.
	const QFont bodyF = fitFont(g.text, "Sora", lightSurf ? QFont::Medium : QFont::Normal, 44 * s, 30 * s,
				    QSizeF(tw, 176 * s));
	const double bh = wrapHeight(g.text, bodyF, tw);
	const double h = padY + topReserve + bh + padY;
	const double tail = sp.shape == Shape::Bubble ? 34 * s : 0;
	const QRectF box(x0, bottom - h - tail + (band ? padY * 0.4 : 0), cw, h);
	const QRectF full = box.adjusted(sp.head == Head::Medal && !band ? -40 * s : 0,
					 -aboveBox - (sp.head == Head::Chip || sp.head == Head::Flag ? 26 * s : 0) -
						 (sp.shape == Shape::Tab ? 50 * s : 0),
					 0, tail);
	if (!pp)
		return full;
	QPainter &p = *pp;
	p.save();
	const QPainterPath shape = shapePath(sp.shape, box, sp.radius, s, t);
	const QRectF content(inner0 + padX + leftReserve, box.top() + padY + topReserve, tw, bh);
	// Each part has its own entrance and exit, one after the other: the
	// shapes behind, the card, the reference, the verse, then the decorations
	// and the sticker. On the way out the order is reversed.
	const double ph = phase();
	auto part = [&](double k0, double k1) { return ease(float(std::clamp((ph - k0) / (k1 - k0), 0.0, 1.0))); };
	const double base = p.opacity();
	const double eBack = part(0.0, 0.42), eCard = part(0.08, 0.5), eRef = part(0.32, 0.66), eText = part(0.45, 1.0),
		     eDeco = part(0.55, 0.92), eTag = part(0.7, 1.0);

	// Behind the card.
	p.save();
	p.setOpacity(base * eBack);
	p.translate(-(1 - eBack) * 70 * s, 0);
	if (sp.deco == Deco::Orbs) {
		for (int i = 0; i < 3; ++i) {
			const double ph = t * (0.5 + 0.17 * i) + i * 2.1;
			const QPointF c(box.left() + box.width() * (0.15 + 0.35 * i) + std::sin(ph) * 40 * s,
					box.top() + std::cos(ph * 1.3) * 22 * s);
			const double r = (110 - 20 * i) * s;
			QRadialGradient rg(c, r);
			rg.setColorAt(0, withA(i == 1 ? P.a2 : P.a, 0.85));
			rg.setColorAt(1, withA(i == 1 ? P.a2 : P.a, 0));
			p.setPen(Qt::NoPen);
			p.setBrush(rg);
			p.drawEllipse(c, r, r);
		}
	} else if (sp.deco == Deco::Halo) {
		const double k = 1 + 0.08 * std::sin(t * 1.6);
		const QPointF c(box.left() + 90 * s, box.top() + 20 * s);
		QRadialGradient rg(c, 260 * s * k);
		rg.setColorAt(0, withA(P.a, 0.55));
		rg.setColorAt(1, withA(P.a, 0));
		p.setPen(Qt::NoPen);
		p.setBrush(rg);
		p.drawEllipse(c, 260 * s * k, 260 * s * k);
	} else if (sp.deco == Deco::Loop) {
		QPainterPath loop;
		const double ph = std::sin(t * 0.7) * 14 * s;
		loop.moveTo(box.left() - 70 * s, box.bottom() + 20 * s);
		loop.cubicTo(box.left() - 10 * s, box.top() - 160 * s + ph, box.left() + 230 * s, box.top() - 170 * s,
			     box.left() + 160 * s, box.top() - 50 * s);
		loop.cubicTo(box.left() + 100 * s, box.top() + 20 * s, box.left() + 60 * s, box.top() - 120 * s,
			     box.left() + 400 * s, box.top() - 70 * s - ph);
		loop.cubicTo(box.left() + 700 * s, box.top() - 30 * s, box.right() - 200 * s, box.top() - 100 * s + ph,
			     box.right() + 40 * s, box.top() + 10 * s);
		QLinearGradient lg(box.topLeft(), box.topRight());
		lg.setColorAt(0, P.a);
		lg.setColorAt(0.6, mix(P.a, P.l, 0.5));
		lg.setColorAt(1, P.a2);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QBrush(lg), 22 * s, Qt::SolidLine, Qt::RoundCap));
		p.drawPath(loop);
	}
	if (sp.shape == Shape::Ribbon) {
		// folded ends behind the card
		for (int side = 0; side < 2; ++side) {
			const double x = side == 0 ? box.left() - 46 * s : box.right() - 30 * s;
			const QRectF end(x, box.top() + 26 * s, 76 * s, box.height());
			QPainterPath e;
			if (side == 0) {
				e.moveTo(end.left(), end.top());
				e.lineTo(end.right(), end.top());
				e.lineTo(end.right(), end.bottom());
				e.lineTo(end.left(), end.bottom());
				e.lineTo(end.left() + 26 * s, end.center().y());
			} else {
				e.moveTo(end.left(), end.top());
				e.lineTo(end.right(), end.top());
				e.lineTo(end.right() - 26 * s, end.center().y());
				e.lineTo(end.right(), end.bottom());
				e.lineTo(end.left(), end.bottom());
			}
			e.closeSubpath();
			p.setPen(Qt::NoPen);
			QLinearGradient eg(end.topLeft(), end.bottomLeft());
			eg.setColorAt(0, mix(c1, Qt::black, 0.25));
			eg.setColorAt(1, mix(c0, Qt::black, 0.4));
			p.setBrush(eg);
			p.drawPath(e);
		}
	}
	if (sp.shape == Shape::Tab) {
		const double twid = std::max(220 * s, QFontMetricsF(refF).horizontalAdvance(ref) + 64 * s);
		const QRectF tab(box.left() + 30 * s, box.top() - 50 * s, twid, 70 * s);
		QPainterPath tp = roundedPath(tab, 20 * s);
		QLinearGradient tg(tab.topLeft(), tab.topRight());
		tg.setColorAt(0, P.a);
		tg.setColorAt(1, mix(P.a, P.a2, 0.6));
		p.setPen(Qt::NoPen);
		p.setBrush(tg);
		p.drawPath(tp);
		p.setPen(readable(mix(P.a, P.a2, 0.3), Qt::white));
		p.setFont(refF);
		p.drawText(QRectF(tab.left(), tab.top(), tab.width(), 50 * s), Qt::AlignCenter, ref);
	}

	if (backCard) { // a tilted card in the accent colours behind
		const QRectF bk = box.adjusted(22 * s, -22 * s, 22 * s, -22 * s);
		p.save();
		p.translate(bk.center());
		p.rotate(lay == Right ? -1.8 : 1.8);
		p.translate(-bk.center());
		QLinearGradient bg2(bk.topLeft(), bk.bottomRight());
		bg2.setColorAt(0, P.a2);
		bg2.setColorAt(1, P.a);
		p.setPen(Qt::NoPen);
		p.setBrush(bg2);
		p.drawPath(shapePath(sp.shape == Shape::Bubble ? Shape::Card : sp.shape, bk, sp.radius, s, t));
		p.restore();
	}
	p.restore();
	// The card opens like a curtain from its left edge.
	p.save();
	p.setOpacity(base * std::min(1.0, eCard * 1.6));
	if (eCard < 1)
		p.setClipRect(QRectF(full.left() - 300 * s, full.top() - 400 * s, (full.width() + 600 * s) * eCard,
				     full.height() + 800 * s),
			      Qt::IntersectClip);
	if (sp.surf != Surf::Glass && sp.shape != Shape::Band)
		softShadow(p, shape, s);
	// The surface.
	{
		QLinearGradient sg(box.topLeft(), box.bottomRight());
		sg.setColorAt(0, c0);
		sg.setColorAt(1, c1);
		QBrush br(sg);
		if (sp.surf == Surf::Glass) {
			QLinearGradient gg(box.topLeft(), box.bottomRight());
			gg.setColorAt(0, withA(c0, 0.82));
			gg.setColorAt(1, withA(c1, 0.72));
			br = QBrush(gg);
		}
		fillShape(p, shape, br);
	}
	// A thin light edge gives depth.
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(withA(lightSurf ? P.a : QColor(Qt::white), lightSurf ? 0.35 : 0.14), 1.5 * s));
	p.drawPath(shape);
	if (sp.shape == Shape::Plaque) {
		p.setPen(QPen(withA(refCol, 0.55), 2 * s));
		p.drawPath(roundedPath(box.adjusted(12 * s, 12 * s, -12 * s, -12 * s), std::max(4.0, sp.radius - 8) * s));
	}
	if (sp.shape == Shape::Ticket) {
		p.setPen(QPen(withA(textCol, 0.3), 2 * s, Qt::DashLine));
		const double x = sp.head == Head::Side ? inner0 + padX + leftReserve - 30 * s : box.right() - 150 * s;
		p.drawLine(QPointF(x, box.top() + 16 * s), QPointF(x, box.bottom() - 16 * s));
	}
	if (sp.shape == Shape::Bracket) {
		const double L = 46 * s;
		p.setPen(QPen(P.a, 6 * s, Qt::SolidLine, Qt::SquareCap));
		const QRectF b = box.adjusted(-8 * s, -8 * s, 8 * s, 8 * s);
		auto corner = [&](QPointF c, double dx, double dy) {
			p.drawLine(c, c + QPointF(dx * L, 0));
			p.drawLine(c, c + QPointF(0, dy * L));
		};
		corner(b.topLeft(), 1, 1);
		corner(b.topRight(), -1, 1);
		corner(b.bottomLeft(), 1, -1);
		corner(b.bottomRight(), -1, -1);
	}

	// Decorations on the card, clipped to it.
	p.save();
	p.setOpacity(base * eDeco);
	p.setClipPath(shape, Qt::IntersectClip);
	switch (sp.deco) {
	case Deco::Shine: {
		const double k = std::fmod(t * 0.28, 1.4) - 0.2;
		const double x = box.left() + box.width() * k;
		QLinearGradient lg(QPointF(x - 140 * s, 0), QPointF(x + 140 * s, 0));
		lg.setColorAt(0, withA(Qt::white, 0));
		lg.setColorAt(0.5, withA(Qt::white, lightSurf ? 0.45 : 0.13));
		lg.setColorAt(1, withA(Qt::white, 0));
		p.setPen(Qt::NoPen);
		p.setBrush(lg);
		QTransform tr;
		p.drawRect(QRectF(x - 140 * s, box.top(), 280 * s, box.height()));
		break;
	}
	case Deco::Dots: {
		p.setPen(Qt::NoPen);
		p.setBrush(withA(lightSurf ? P.a : QColor(Qt::white), lightSurf ? 0.16 : 0.1));
		for (double y = box.top() + 18 * s; y < box.bottom(); y += 24 * s)
			for (double x = box.right() - 300 * s; x < box.right() - 10 * s; x += 24 * s)
				p.drawEllipse(QPointF(x, y), 2.6 * s, 2.6 * s);
		break;
	}
	case Deco::Stripes: {
		const double off = std::fmod(t * 40 * s, 40 * s);
		p.setPen(QPen(withA(P.a, 0.22), 12 * s));
		for (double x = box.right() - 340 * s - 80 * s + off; x < box.right() + 80 * s; x += 40 * s)
			p.drawLine(QPointF(x, box.bottom()), QPointF(x + 70 * s, box.top()));
		break;
	}
	case Deco::Lines: {
		p.setPen(QPen(withA(lightSurf ? P.a : P.l, 0.22), 2 * s));
		for (int i = 0; i < 9; ++i) {
			const double x = box.right() - 40 * s - i * 26 * s;
			p.drawLine(QPointF(x, box.top()), QPointF(x + 90 * s, box.bottom()));
		}
		break;
	}
	case Deco::Waves: {
		for (int k = 0; k < 2; ++k) {
			QPainterPath w;
			const double base = box.bottom() - (14 + 14 * k) * s;
			w.moveTo(box.left(), box.bottom());
			for (int i = 0; i <= 60; ++i) {
				const double x = box.left() + box.width() * i / 60;
				w.lineTo(x, base + 9 * s * std::sin(i * 0.34 + t * (1.3 + 0.5 * k) + k));
			}
			w.lineTo(box.right(), box.bottom());
			w.closeSubpath();
			p.setPen(Qt::NoPen);
			p.setBrush(withA(k == 0 ? P.a2 : P.a, 0.5));
			p.drawPath(w);
		}
		break;
	}
	case Deco::Bars: {
		p.setPen(Qt::NoPen);
		for (int i = 0; i < 9; ++i) {
			const double hh = (16 + 22 * (0.5 + 0.5 * std::sin(t * 4 + i * 0.9))) * s;
			const QRectF r(box.right() - 50 * s - i * 16 * s, box.bottom() - 16 * s - hh, 8 * s, hh);
			p.setBrush(withA(mix(P.a, P.a2, i / 8.0), 0.8));
			p.drawRoundedRect(r, 4 * s, 4 * s);
		}
		break;
	}
	case Deco::Quotes: {
		QFont qf = font("Sora", 180 * s, QFont::ExtraBold);
		p.setFont(qf);
		p.setPen(withA(lightSurf ? P.a : P.l, 0.22));
		p.drawText(QRectF(box.right() - 150 * s, box.top() - 40 * s, 150 * s, 220 * s), Qt::AlignCenter,
			   QString::fromUtf8("”"));
		break;
	}
	default:
		break;
	}
	p.restore();
	p.restore(); // end of the card

	// Decorations that may leave the card.
	p.save();
	p.setOpacity(base * eDeco);
	switch (sp.deco) {
	case Deco::Sparkles:
		for (int i = 0; i < 4; ++i) {
			const double tw2 = 0.5 + 0.5 * std::sin(t * 2.4 + i * 1.7);
			const QPointF c(box.right() - (40 + 70 * i) * s, box.top() - (6 + 22 * (i % 2)) * s);
			star(p, c, (8 + 8 * tw2) * s, withA(i % 2 ? P.l : Qt::white, 0.5 + 0.5 * tw2), t * 0.6 + i);
		}
		break;
	case Deco::Glow: {
		const double k = 0.55 + 0.45 * std::sin(t * 2.2);
		p.setBrush(Qt::NoBrush);
		for (int i = 3; i >= 1; --i) {
			p.setPen(QPen(withA(P.a, 0.16 * k * (4 - i)), i * 10 * s));
			p.drawPath(shape);
		}
		p.setPen(QPen(withA(mix(P.a, Qt::white, 0.4), 0.9), 2.5 * s));
		p.drawPath(shape);
		break;
	}
	case Deco::Tracer: {
		const QPointF c = pointOnPath(shape, t * 0.12);
		QRadialGradient rg(c, 40 * s);
		rg.setColorAt(0, withA(Qt::white, 0.95));
		rg.setColorAt(0.3, withA(P.l, 0.7));
		rg.setColorAt(1, withA(P.a, 0));
		p.setPen(Qt::NoPen);
		p.setBrush(rg);
		p.drawEllipse(c, 40 * s, 40 * s);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(withA(P.a, 0.6), 2.5 * s));
		p.drawPath(shape);
		break;
	}
	case Deco::Confetti:
		for (int i = 0; i < 5; ++i) {
			const double bob = std::sin(t * 1.8 + i) * 6 * s;
			const QPointF c(box.left() + box.width() * (0.55 + 0.09 * i), box.top() - 18 * s + bob - (i % 2) * 18 * s);
			p.save();
			p.translate(c);
			p.rotate(-30 + 25 * i + t * 20 * (i % 2 ? 1 : -1));
			p.setPen(Qt::NoPen);
			p.setBrush(i % 3 == 0 ? P.a2 : (i % 3 == 1 ? P.a : P.l));
			p.drawRoundedRect(QRectF(-14 * s, -5 * s, 28 * s, 10 * s), 5 * s, 5 * s);
			p.restore();
		}
		break;
	default:
		break;
	}

	p.restore();

	// The reference.
	p.save();
	p.setOpacity(base * eRef);
	p.translate(0, (1 - eRef) * 26 * s);
	p.setFont(refF);
	switch (sp.head) {
	case Head::Chip: {
		const double w = QFontMetricsF(refF).horizontalAdvance(ref) + 48 * s;
		const QRectF chip(centred ? box.center().x() - w / 2 : inner0 + 40 * s, box.top() - 26 * s, w, 50 * s);
		QLinearGradient cg(chip.topLeft(), chip.topRight());
		const QColor ca = lightSurf ? P.a : mix(P.a, P.l, 0.15);
		cg.setColorAt(0, ca);
		cg.setColorAt(1, mix(ca, P.a2, 0.55));
		p.setPen(Qt::NoPen);
		p.setBrush(cg);
		p.drawRoundedRect(chip, 25 * s, 25 * s);
		p.setPen(readable(mix(ca, P.a2, 0.25), Qt::white));
		p.drawText(chip, Qt::AlignCenter, ref);
		break;
	}
	case Head::Inline:
		if (sp.shape != Shape::Tab) {
			p.setPen(refCol);
			p.drawText(QRectF(content.left(), box.top() + padY + (sp.shape == Shape::Arc || sp.shape == Shape::Wave ? 18 * s : 0) - 4 * s,
					  tw, refLineH),
				   (centred ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter, ref);
		}
		break;
	case Head::Underline: {
		const double y = box.top() + padY - 6 * s;
		p.setPen(refCol);
		p.drawText(QRectF(content.left(), y, tw, refLineH), (centred ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter, ref);
		const double w = QFontMetricsF(refF).horizontalAdvance(ref);
		const double ux = centred ? content.center().x() - w / 2 : content.left();
		QPainterPath u;
		u.moveTo(ux, y + refLineH + 6 * s);
		u.cubicTo(ux + w * 0.3, y + refLineH + 1 * s, ux + w * 0.7, y + refLineH + 12 * s, ux + w + 10 * s,
			  y + refLineH + 4 * s);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(P.a2, 5 * s, Qt::SolidLine, Qt::RoundCap));
		p.drawPath(u);
		break;
	}
	case Head::TopBar: {
		QRectF bar(box.left(), box.top(), box.width(), 54 * s);
		p.save();
		p.setClipPath(shape, Qt::IntersectClip);
		QLinearGradient bg(bar.topLeft(), bar.topRight());
		bg.setColorAt(0, P.a);
		bg.setColorAt(0.7, mix(P.a, P.a2, 0.5));
		bg.setColorAt(1, withA(P.a2, 0.0));
		p.setPen(Qt::NoPen);
		p.setBrush(bg);
		p.drawRect(bar);
		p.restore();
		p.setPen(readable(P.a, Qt::white));
		p.drawText(QRectF(content.left(), bar.top(), tw, bar.height()), (centred ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter, ref);
		break;
	}
	case Head::Side: {
		const QRectF side(band ? 0 : box.left(), box.top(), (band ? inner0 : 0) + padX + leftReserve - 30 * s, box.height());
		p.save();
		p.setClipPath(shape, Qt::IntersectClip);
		QLinearGradient sg2(side.topLeft(), side.topRight());
		sg2.setColorAt(0, P.a);
		sg2.setColorAt(0.75, mix(P.a, c0, 0.4));
		sg2.setColorAt(1, withA(mix(P.a, c0, 0.7), 0.0));
		p.setPen(Qt::NoPen);
		p.setBrush(sg2);
		p.drawRect(side.adjusted(0, 0, 40 * s, 0));
		p.restore();
		const QFont big = fitFont(g.title, "Sora", QFont::Bold, 40 * s, 22 * s, QSizeF(side.width() - 60 * s, side.height() - 30 * s));
		p.setFont(big);
		p.setPen(readable(P.a, Qt::white));
		p.drawText(side.adjusted(30 * s + (band ? inner0 - 30 * s : 0), 0, -20 * s, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, g.title);
		break;
	}
	case Head::Medal: {
		const double r = 82 * s;
		const QPointF c(band ? inner0 + 60 * s : box.left() + 30 * s, box.center().y());
		QRadialGradient mg(c - QPointF(20 * s, 20 * s), r * 1.4);
		mg.setColorAt(0, mix(P.a, Qt::white, 0.25));
		mg.setColorAt(1, mix(P.a, P.a2, 0.45));
		p.setPen(QPen(Qt::white, 5 * s));
		p.setBrush(mg);
		p.drawEllipse(c, r, r);
		if (sp.deco == Deco::Ring) {
			p.save();
			p.translate(c);
			p.rotate(std::fmod(t * 60, 360));
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(withA(P.l, 0.9), 4 * s, Qt::DashLine, Qt::RoundCap));
			p.drawEllipse(QPointF(0, 0), r + 16 * s, r + 16 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(P.a2);
			p.drawEllipse(QPointF(r + 16 * s, 0), 8 * s, 8 * s);
			p.restore();
		}
		const QString num = g.title.section(' ', -1);
		const QString book = g.title.section(' ', 0, -2);
		const QFont nf = fitFont(num, "Sora", QFont::ExtraBold, 46 * s, 20 * s, QSizeF(r * 1.6, r * 0.9));
		p.setFont(nf);
		p.setPen(readable(mix(P.a, P.a2, 0.2), Qt::white));
		p.drawText(QRectF(c.x() - r, c.y() - r * 0.62, 2 * r, r), Qt::AlignCenter, num);
		p.setFont(font("Sora", 15 * s, QFont::Bold, 1.5 * s));
		p.drawText(QRectF(c.x() - r, c.y() + r * 0.22, 2 * r, r * 0.4), Qt::AlignCenter, book.toUpper());
		break;
	}
	case Head::Vertical: {
		const QRectF strip(box.left(), box.top(), 70 * s, box.height());
		p.save();
		p.setClipPath(shape, Qt::IntersectClip);
		QLinearGradient vg(strip.topLeft(), strip.bottomLeft());
		vg.setColorAt(0, P.a);
		vg.setColorAt(1, mix(P.a, P.a2, 0.7));
		p.setPen(Qt::NoPen);
		p.setBrush(vg);
		p.drawRect(strip);
		p.restore();
		p.save();
		p.translate(strip.center());
		p.rotate(-90);
		const QFont vf = fitFont(ref, "Sora", QFont::Bold, 22 * s, 12 * s, QSizeF(strip.height() - 16 * s, 40 * s));
		p.setFont(vf);
		p.setPen(readable(mix(P.a, P.a2, 0.35), Qt::white));
		p.drawText(QRectF(-strip.height() / 2, -strip.width() / 2, strip.height(), strip.width()), Qt::AlignCenter, ref);
		p.restore();
		break;
	}
	case Head::Flag: {
		const double w = QFontMetricsF(refF).horizontalAdvance(ref) + 52 * s;
		const QPointF c(centred ? box.center().x() : inner0 + 60 * s + w / 2, box.top() - 4 * s);
		p.save();
		p.translate(c);
		p.rotate(-4 + std::sin(t * 1.2) * 1.2);
		const QRectF r(-w / 2, -26 * s, w, 52 * s);
		QLinearGradient fg(r.topLeft(), r.topRight());
		fg.setColorAt(0, P.a2);
		fg.setColorAt(1, mix(P.a2, P.a, 0.55));
		p.setPen(QPen(Qt::white, 3 * s));
		p.setBrush(fg);
		p.drawRoundedRect(r, 26 * s, 26 * s);
		p.setPen(readable(mix(P.a2, P.a, 0.25), Qt::white));
		p.drawText(r, Qt::AlignCenter, ref);
		p.restore();
		break;
	}
	case Head::BigRef: {
		const QFont big = fitFont(g.title, "Sora", QFont::ExtraBold, 96 * s, 40 * s, QSizeF(innerW * 0.8, 120 * s));
		QPainterPath tp;
		const double bw = QFontMetricsF(big).horizontalAdvance(g.title);
		tp.addText(QPointF(centred ? box.center().x() - bw / 2 : box.left() + 36 * s, box.top() + 14 * s), big, g.title);
		p.save();
		p.translate(3 * s, 5 * s);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 110));
		p.drawPath(tp);
		p.restore();
		const QRectF tb = tp.boundingRect();
		QLinearGradient tg(tb.topLeft(), tb.topRight());
		tg.setColorAt(0, mix(P.a, Qt::white, 0.15));
		tg.setColorAt(1, P.a2);
		p.setPen(QPen(Qt::white, 3 * s));
		p.setBrush(tg);
		p.drawPath(tp);
		break;
	}
	}

	p.restore();

	// The verse itself, word by word.
	Reveal tr = rv;
	tr.words = true;
	tr.chars = std::min(rv.words ? rv.chars : 1.0, eText);
	if (!rv.words && rv.chars < 1)
		tr = rv; // the chosen animation writes letter by letter
	tr.opacity = rv.opacity * std::min(1.0, eText * 3);
	p.setPen(textCol);
	drawWrapped(p, g.text, bodyF, content, centred, tr);

	// The tag (« Verset du jour ») as a tilted sticker, top right.
	if (!g.tag.isEmpty() && sp.head != Head::Flag) {
		const QColor tb = lightSurf ? P.a2 : Qt::white;
		const QColor tf = readable(tb, lightSurf ? QColor(Qt::white) : P.f1);
		const QPointF c(box.right() - 130 * s, box.top() - 4 * s);
		p.save();
		p.setOpacity(base * std::min(1.0, eTag * 2));
		const double k = 0.3 + 0.7 * eTag + 0.12 * std::sin(eTag * kPi);
		p.translate(c);
		p.scale(k, k);
		p.rotate((1 - eTag) * 25);
		p.translate(-c);
		sticker(p, c, g.tag, tb, tf, s, -4);
		p.restore();
	}
	p.restore();
	return full;
}

} // namespace hstyle
