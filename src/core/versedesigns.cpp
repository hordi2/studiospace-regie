// The richer verse designs: layered shapes, gradients, ribbons, cut-outs and
// decorations that keep moving while the verse is on screen.
#include "habillagestyles.h"
#include "ui/i18n.h"
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPaintEngine>
#include <QTransform>
#include <algorithm>
#include <cmath>

using namespace hdraw;

namespace {

constexpr double kPi = 3.14159265358979323846;

QColor alpha(QColor c, double a)
{
	c.setAlphaF(std::clamp(c.alphaF() * a, 0.0, 1.0));
	return c;
}

// Between two colours (0 = a, 1 = b): the charter blends, never flat blocks side by side.
QColor mix(const QColor &a, const QColor &b, double k)
{
	return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * k, a.greenF() + (b.greenF() - a.greenF()) * k,
				a.blueF() + (b.blueF() - a.blueF()) * k, a.alphaF() + (b.alphaF() - a.alphaF()) * k);
}

QPainterPath rounded(const QRectF &r, double rad)
{
	QPainterPath p;
	p.addRoundedRect(r, rad, rad);
	return p;
}

QLinearGradient grad(const QRectF &r, const QColor &a, const QColor &b, double angleDeg = 0)
{
	const QPointF c = r.center();
	const double rad = angleDeg * kPi / 180;
	const double len = std::hypot(r.width(), r.height()) / 2;
	const QPointF d(std::cos(rad) * len, std::sin(rad) * len);
	QLinearGradient g(c - d, c + d);
	g.setColorAt(0, a);
	g.setColorAt(1, b);
	return g;
}

// A soft shadow under a shape (a few widening translucent outlines).
void shadow(QPainter &p, const QPainterPath &path, double s, double strength = 1)
{
	p.save();
	p.translate(0, 12 * s);
	p.setBrush(Qt::NoBrush);
	for (int i = 4; i >= 1; --i) {
		p.setPen(QPen(QColor(0, 0, 0, int(22 * strength)), i * 9 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(path);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, int(70 * strength)));
	p.drawPath(path);
	p.restore();
}

void sparkle(QPainter &p, const QPointF &c, double r, const QColor &col, double rot = 0)
{
	QPainterPath path;
	for (int i = 0; i < 8; ++i) {
		const double a = rot + i * kPi / 4;
		const double rr = (i % 2 == 0) ? r : r * 0.28;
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

// Colours of a design: the charter, or the team's own (Personnaliser).
struct Pal {
	QColor a, b, c, d, text, ref;
};

Pal palette(const QColor &a, const QColor &b, const QColor &c, const QColor &d, const QColor &text, const QColor &ref)
{
	return {pick(Role::Accent, a), pick(Role::Fill, b), pick(Role::Accent2, c), pick(Role::Light, d),
		pick(Role::Text, text), pick(Role::Ref, ref)};
}

struct Body {
	QFont font;
	double h = 0;
};

Body body(const QString &text, double width, double maxPx, double s, QFont::Weight w = QFont::Light,
	  const char *family = "Sora")
{
	Body b;
	b.font = fitFont(text, family, w, maxPx * s, 22 * s, QSizeF(width, 156 * s));
	b.h = wrapHeight(text, b.font, width);
	return b;
}

void refText(QPainter &p, const QRectF &r, const QString &ref, const QColor &col, double s, double px = 24,
	     int align = Qt::AlignLeft | Qt::AlignVCenter)
{
	p.setPen(col);
	p.setFont(font("Sora", px * s, QFont::Bold, 3 * s));
	p.drawText(r, align, ref.toUpper());
}

double refLine(double s, double px = 24) { return QFontMetricsF(font("Sora", px * s, QFont::Bold, 3 * s)).height(); }

void tagSticker(QPainter &p, const QRectF &box, const QString &tag, const QColor &bg, const QColor &fg, double s,
		double bob = 0)
{
	sticker(p, QPointF(box.right() - 120 * s, box.top() - 4 * s + bob), tag, bg, fg, s, -5);
}

QPainterPath parallelogram(const QRectF &r, double skew)
{
	QPainterPath p;
	p.moveTo(r.left() + skew, r.top());
	p.lineTo(r.right(), r.top());
	p.lineTo(r.right() - skew, r.bottom());
	p.lineTo(r.left(), r.bottom());
	p.closeSubpath();
	return p;
}

// An organic blob around a centre, its outline slowly moving with t.
QPainterPath blob(const QPointF &c, double r, double t, double seed)
{
	QPainterPath p;
	const int n = 8;
	QVector<QPointF> pts;
	for (int i = 0; i < n; ++i) {
		const double a = i * 2 * kPi / n;
		const double k = 1 + 0.16 * std::sin(a * 3 + t * 0.9 + seed) + 0.08 * std::sin(a * 5 - t * 0.6 + seed);
		pts << c + QPointF(std::cos(a) * r * k, std::sin(a) * r * k);
	}
	for (int i = 0; i < n; ++i) {
		const QPointF p0 = pts[i], p1 = pts[(i + 1) % n];
		const QPointF mid = (p0 + p1) / 2;
		if (i == 0)
			p.moveTo((pts[n - 1] + p0) / 2);
		p.quadTo(p0, mid);
	}
	p.closeSubpath();
	return p;
}

struct Design {
	const char *id, *label;
	bool moving; // decorations move while on screen
};

const QVector<Design> &designs()
{
	static const QVector<Design> list = {
		{"aurore", "Aurore : contour en dégradé qui tourne", true},
		{"capsules", "Capsules superposées", true},
		{"ruban_boucle", "Grande boucle de ruban", true},
		{"verre", "Verre dépoli sur halos", true},
		{"stickers", "Stickers flottants", true},
		{"biseau", "Bandes biseautées en relief", true},
		{"halo", "Médaillon et ondes", true},
		{"bulle", "Bulle de parole", false},
		{"duo", "Deux cartes superposées", false},
		{"neon", "Néon bleu", true},
		{"vague", "Vagues pleine largeur", true},
		{"constellation", "Constellation", true},
		{"decoupe", "Carte découpée et médaillon", false},
		{"ticket", "Ticket", false},
		{"orbite", "Orbite", true},
		{"lumiere", "Carte lumineuse et reflet", true},
		{"rayures", "Bandeau à rayures qui défilent", true},
		{"blob", "Formes organiques", true},
		{"titre_geant", "Référence géante en dégradé", false},
		{"relief", "Trois couches en relief", true},
	};
	return list;
}

// A paint device that sends every drawing of a design to the real painter,
// part by part, each with its own entrance: part k of n fades in and rises
// between 0.7·k/n and 0.7·k/n + 0.3 of the graphic's progress.
class StagedEngine : public QPaintEngine {
public:
	StagedEngine(QPainter *dst, int parts, double phase, double s)
		: QPaintEngine(QPaintEngine::AllFeatures), m_dst(dst), m_parts(parts), m_phase(phase), m_s(s)
	{
	}
	bool begin(QPaintDevice *) override { return true; }
	bool end() override { return true; }
	void updateState(const QPaintEngineState &) override {}
	Type type() const override { return QPaintEngine::User; }
	int count() const { return m_k; }

	void drawPath(const QPainterPath &path) override
	{
		if (prepare()) {
			m_dst->drawPath(path);
			m_dst->restore();
		}
	}
	void drawPolygon(const QPointF *points, int n, PolygonDrawMode mode) override
	{
		if (!prepare())
			return;
		if (mode == PolylineMode)
			m_dst->drawPolyline(points, n);
		else
			m_dst->drawPolygon(points, n, mode == WindingMode ? Qt::WindingFill : Qt::OddEvenFill);
		m_dst->restore();
	}
	void drawPixmap(const QRectF &r, const QPixmap &pm, const QRectF &sr) override
	{
		if (prepare()) {
			m_dst->drawPixmap(r, pm, sr);
			m_dst->restore();
		}
	}
	void drawImage(const QRectF &r, const QImage &img, const QRectF &sr, Qt::ImageConversionFlags) override
	{
		if (prepare()) {
			m_dst->drawImage(r, img, sr);
			m_dst->restore();
		}
	}
	void drawTextItem(const QPointF &p, const QTextItem &ti) override
	{
		if (prepare()) {
			m_dst->drawTextItem(p, ti);
			m_dst->restore();
		}
	}

private:
	// Copies the design painter's state onto the real one, with this part's entrance.
	bool prepare()
	{
		const int k = m_k++;
		if (m_parts < 0)
			return false; // counting pass
		const double start = 0.7 * k / std::max(1, m_parts);
		const double e = ease(float(std::clamp((m_phase - start) / 0.3, 0.0, 1.0)));
		if (e <= 0.001)
			return false;
		QPainter *src = painter();
		m_dst->save();
		m_dst->setTransform(src->transform() * QTransform::fromTranslate(0, (1 - e) * 26 * m_s), true);
		m_dst->setOpacity(m_dst->opacity() * src->opacity() * e);
		m_dst->setPen(src->pen());
		m_dst->setBrush(src->brush());
		m_dst->setFont(src->font());
		m_dst->setRenderHints(src->renderHints());
		m_dst->setCompositionMode(src->compositionMode());
		m_dst->setBrushOrigin(src->brushOrigin());
		if (src->hasClipping())
			m_dst->setClipPath(src->clipPath(), Qt::IntersectClip);
		return true;
	}
	QPainter *m_dst;
	int m_parts;
	double m_phase, m_s;
	int m_k = 0;
};

class StagedDevice : public QPaintDevice {
public:
	StagedDevice(QPainter *dst, int parts, double phase, double s) : m_dev(dst->device()), m_engine(dst, parts, phase, s) {}
	QPaintEngine *paintEngine() const override { return const_cast<StagedEngine *>(&m_engine); }
	int parts() const { return m_engine.count(); }

protected:
	int metric(PaintDeviceMetric m) const override
	{
		switch (m) {
		case PdmWidth: return m_dev->width();
		case PdmHeight: return m_dev->height();
		case PdmWidthMM: return m_dev->widthMM();
		case PdmHeightMM: return m_dev->heightMM();
		case PdmNumColors: return m_dev->colorCount();
		case PdmDepth: return m_dev->depth();
		case PdmDpiX: return m_dev->logicalDpiX();
		case PdmDpiY: return m_dev->logicalDpiY();
		case PdmPhysicalDpiX: return m_dev->physicalDpiX();
		case PdmPhysicalDpiY: return m_dev->physicalDpiY();
		case PdmDevicePixelRatio: return int(m_dev->devicePixelRatio());
		case PdmDevicePixelRatioScaled: return int(m_dev->devicePixelRatioF() * devicePixelRatioFScale());
		default: return 0;
		}
	}

private:
	QPaintDevice *m_dev;
	StagedEngine m_engine;
};

} // namespace

namespace hstyle {

QVector<Choice> verseDesigns()
{
	QVector<Choice> out;
	for (const Design &d : designs())
		out.append({d.id, T(d.label)});
	out += composedDesigns();
	return out;
}

bool isVerseDesign(const QString &id)
{
	for (const Design &d : designs())
		if (id == d.id)
			return true;
	return isComposed(id);
}

bool verseDesignMoves(const QString &id)
{
	if (isComposed(id))
		return composedMoves(id);
	for (const Design &d : designs())
		if (id == d.id)
			return d.moving;
	return false;
}

static QRectF paintDesignDirect(QPainter *pp, const QString &id, const Graphic &g, double W, double bottom, double s,
				const Reveal &rv);

QRectF paintVerseDesign(QPainter *pp, const QString &id, const Graphic &g, double W, double bottom, double s,
			const Reveal &rv)
{
	if (isComposed(id))
		return paintComposed(pp, id, g, W, bottom, s, rv);
	const double ph = hdraw::phase();
	if (!pp || ph >= 0.999 || ph <= 0.0 || !pp->device())
		return paintDesignDirect(pp, id, g, W, bottom, s, rv);
	// Each shape and each text of the design comes in on its own, in the
	// order it is drawn (shapes behind, card, reference, verse, stickers), and
	// leaves in the reverse order. A first pass counts the parts.
	StagedDevice counter(pp, -1, 0, s);
	{
		QPainter cp(&counter);
		paintDesignDirect(&cp, id, g, W, bottom, s, rv);
	}
	StagedDevice staged(pp, counter.parts(), ph, s);
	QRectF box;
	{
		QPainter sp(&staged);
		box = paintDesignDirect(&sp, id, g, W, bottom, s, rv);
	}
	return box;
}

static QRectF paintDesignDirect(QPainter *pp, const QString &id, const Graphic &g, double W, double bottom, double s,
				const Reveal &rv)
{
	const double t = hdraw::clock();
	const double cw = std::min(1480 * s, W - 220 * s);
	const double x0 = (W - cw) / 2;
	const QString ref = g.title;
	const QColor white = Qt::white;
	const Pal P = palette(kBlue, kNight, kRed, kSky, white, kSky);
	auto drawBody = [&](const Body &b, const QRectF &r, const QColor &col, bool center = false) {
		pp->setPen(col);
		drawWrapped(*pp, g.text, b.font, QRectF(r.left(), r.top(), r.width(), b.h), center, rv);
	};

	if (id == "aurore") {
		const double pad = 58 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double h = 60 * s + b.h + 44 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 30 * s);
		shadow(p, card, s);
		fillShape(p, card, grad(box, P.b, alpha(mix(P.b, P.a, 0.5), 0.97), 90));
		QConicalGradient cg(box.center(), std::fmod(t * 50, 360));
		cg.setColorAt(0, P.a);
		cg.setColorAt(0.33, P.c);
		cg.setColorAt(0.66, P.d);
		cg.setColorAt(1, P.a);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QBrush(cg), 20 * s));
		p.setOpacity(p.opacity() * 0.4);
		p.drawPath(card);
		p.setOpacity(p.opacity() / 0.4);
		p.setPen(QPen(QBrush(cg), 5.5 * s));
		p.drawPath(card);
		const QFont cf = font("Sora", 22 * s, QFont::Bold, 2.5 * s);
		const double chipW = QFontMetricsF(cf).horizontalAdvance(ref.toUpper()) + 48 * s;
		const QRectF chip(box.left() + 44 * s, box.top() - 24 * s, chipW, 48 * s);
		fillShape(p, rounded(chip, 24 * s), grad(chip, P.a, P.c), true);
		p.setPen(white);
		p.setFont(cf);
		p.drawText(chip, Qt::AlignCenter, ref.toUpper());
		drawBody(b, QRectF(box.left() + pad, box.top() + 52 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.d, P.b, s);
		return box;
	}

	if (id == "capsules") {
		const double padL = 30 * s;
		const Body b0 = body(g.text, cw - 200 * s, 36, s, QFont::Medium, "DM Sans");
		const double h = std::max(116 * s, b0.h + refLine(s, 20) + 52 * s);
		const double d = h - 22 * s;
		const double tw = cw - padL - d - 70 * s;
		const Body b = body(g.text, tw, 36, s, QFont::Medium, "DM Sans");
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const double sway = std::sin(t * 1.3) * 6 * s;
		const QRectF back1(box.left() - 46 * s + sway, box.top() - 26 * s, cw * 0.55, h * 0.8);
		const QRectF back2(box.left() + cw * 0.5 - sway, box.top() + 30 * s, cw * 0.52, h * 0.82);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(back1, alpha(P.d, 0.75), alpha(P.a, 0.2)));
		p.drawRoundedRect(back1, back1.height() / 2, back1.height() / 2);
		p.setBrush(grad(back2, alpha(P.a, 0.15), alpha(P.c, 0.85)));
		p.drawRoundedRect(back2, back2.height() / 2, back2.height() / 2);
		const QPainterPath main = rounded(box, h / 2);
		shadow(p, main, s);
		fillShape(p, main, grad(box, alpha(P.b, 0.96), alpha(mix(P.b, P.a, 0.6), 0.96)));
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QBrush(grad(box, alpha(P.a, 0.9), alpha(P.c, 0.9))), 2.5 * s));
		p.drawPath(main);
		const double k = 1 + 0.04 * std::sin(t * 2.2);
		const QPointF cc(box.left() + 11 * s + d / 2, box.center().y());
		const QRectF circ(cc.x() - d / 2 * k, cc.y() - d / 2 * k, d * k, d * k);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(circ, P.a, P.d, 45));
		p.drawEllipse(circ);
		QPainterPath check;
		check.moveTo(cc + QPointF(-d * 0.18, 0));
		check.lineTo(cc + QPointF(-d * 0.04, d * 0.14));
		check.lineTo(cc + QPointF(d * 0.2, -d * 0.14));
		p.setPen(QPen(white, 7 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(check);
		const double x = box.left() + 11 * s + d + 34 * s;
		const double rl = refLine(s, 20);
		const double top = box.center().y() - (rl + 6 * s + b.h) / 2;
		refText(p, QRectF(x, top, tw, rl), ref, P.ref, s, 20);
		drawBody(b, QRectF(x, top + rl + 6 * s, tw, b.h), P.text);
		sticker(p, QPointF(box.right() - 90 * s, box.top() - 2 * s), g.tag, P.c, white, s, 4);
		return box;
	}

	if (id == "ruban_boucle") {
		const double pad = 60 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s);
		const double h = 42 * s + rl + 12 * s + b.h + 42 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const double L = box.left(), T = box.top(), R = box.right(), B = box.bottom();
		const double dy = std::sin(t * 0.9) * 8 * s;
		QPainterPath rib;
		rib.moveTo(L - 90 * s, B + 20 * s);
		rib.cubicTo(L + 60 * s, T - 230 * s + dy, L + 360 * s, T - 220 * s + dy, L + 320 * s, T - 50 * s);
		rib.cubicTo(L + 290 * s, T + 70 * s, L + 130 * s, T + 30 * s, L + 190 * s, T - 80 * s + dy);
		rib.cubicTo(L + 260 * s, T - 200 * s + dy, R - 260 * s, T - 160 * s - dy, R + 80 * s, T + 20 * s);
		QLinearGradient rg(QPointF(L - 90 * s, 0), QPointF(R + 80 * s, 0));
		rg.setColorAt(0, P.a);
		rg.setColorAt(0.5, P.d);
		rg.setColorAt(1, P.c);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QBrush(rg), 38 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(rib);
		p.setPen(QPen(alpha(white, 0.35), 4 * s, Qt::SolidLine, Qt::RoundCap));
		p.drawPath(rib);
		const QPainterPath card = rounded(box, 30 * s);
		shadow(p, card, s);
		fillShape(p, card, grad(box, alpha(P.b, 0.97), alpha(mix(P.b, P.c, 0.35), 0.97), 0));
		refText(p, QRectF(L + pad, T + 42 * s, tw, rl), ref, P.ref, s);
		drawBody(b, QRectF(L + pad, T + 42 * s + rl + 12 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.c, white, s);
		return box;
	}

	if (id == "verre") {
		const double pad = 60 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const QFont cf = font("Sora", 21 * s, QFont::Bold, 2.5 * s);
		const double h = 40 * s + 46 * s + 16 * s + b.h + 40 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		auto halo = [&](QPointF c, double r, QColor col) {
			QRadialGradient rg(c, r);
			rg.setColorAt(0, alpha(col, 0.9));
			rg.setColorAt(1, alpha(col, 0));
			p.setPen(Qt::NoPen);
			p.setBrush(rg);
			p.drawEllipse(c, r, r);
		};
		halo(QPointF(box.left() + 120 * s + std::sin(t * 0.7) * 40 * s, box.top() + 10 * s), 260 * s, P.a);
		halo(QPointF(box.right() - 160 * s - std::sin(t * 0.6) * 50 * s, box.bottom() - 10 * s), 240 * s, P.c);
		const QPainterPath card = rounded(box, 34 * s);
		fillShape(p, card, alpha(P.b, 0.55));
		QLinearGradient hl(box.topLeft(), box.bottomLeft());
		hl.setColorAt(0, QColor(255, 255, 255, 60));
		hl.setColorAt(1, QColor(255, 255, 255, 14));
		p.setBrush(hl);
		p.setPen(QPen(QColor(255, 255, 255, 100), 1.5 * s));
		p.drawPath(card);
		const double cwid = QFontMetricsF(cf).horizontalAdvance(ref.toUpper()) + 44 * s;
		const QRectF chip(box.left() + pad, box.top() + 40 * s, cwid, 46 * s);
		p.setPen(Qt::NoPen);
		p.setBrush(white);
		p.drawRoundedRect(chip, 23 * s, 23 * s);
		p.setPen(P.b);
		p.setFont(cf);
		p.drawText(chip, Qt::AlignCenter, ref.toUpper());
		drawBody(b, QRectF(box.left() + pad, chip.bottom() + 16 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.a, white, s);
		return box;
	}

	if (id == "stickers") {
		const double pad = 70 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double h = 64 * s + b.h + 46 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 28 * s);
		shadow(p, card, s);
		fillShape(p, card, grad(box, alpha(P.b, 0.97), alpha(mix(P.b, P.a, 0.45), 0.97), 0));
		const QRectF bar(box.left() + 28 * s, box.top() + 30 * s, 9 * s, h - 60 * s);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(bar, P.a, P.c, 90));
		p.drawRoundedRect(bar, 4.5 * s, 4.5 * s);
		drawBody(b, QRectF(box.left() + pad, box.top() + 60 * s, tw, b.h), P.text);
		const double bob = std::sin(t * 2.0) * 4 * s, bob2 = std::sin(t * 2.0 + 1.7) * 4 * s;
		p.save();
		p.translate(box.left() + 170 * s, box.top() + bob);
		p.rotate(-6);
		const QFont sf = font("Sora", 26 * s, QFont::Bold, 2 * s);
		const double sw = QFontMetricsF(sf).horizontalAdvance(ref.toUpper()) + 46 * s;
		const QRectF st(-sw / 2, -27 * s, sw, 54 * s);
		p.setBrush(white);
		p.drawRoundedRect(st.adjusted(-4 * s, -4 * s, 4 * s, 4 * s), 31 * s, 31 * s);
		p.setBrush(grad(st, P.a, P.a.darker(130)));
		p.drawRoundedRect(st, 27 * s, 27 * s);
		p.setPen(white);
		p.setFont(sf);
		p.drawText(st, Qt::AlignCenter, ref.toUpper());
		p.restore();
		sticker(p, QPointF(box.right() - 140 * s, box.top() - 2 * s + bob2), g.tag, P.c, white, s, 7);
		sparkle(p, QPointF(box.right() - 40 * s, box.bottom() - 30 * s + bob), 22 * s, P.d, t * 0.8);
		sparkle(p, QPointF(box.right() - 76 * s, box.bottom() - 62 * s - bob), 11 * s, white, -t);
		return box;
	}

	if (id == "biseau") {
		const double blockW = 330 * s, skew = 46 * s, pad = 46 * s;
		const double tw = cw - blockW - 2 * pad - skew;
		const Body b = body(g.text, tw, 40, s);
		const double h = std::max(150 * s, b.h + 2 * 38 * s);
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath back = parallelogram(box.translated(18 * s, 14 * s), skew);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(box, P.c, alpha(P.a, 0.9)));
		p.drawPath(back);
		const QPainterPath main = parallelogram(box, skew);
		shadow(p, main, s, 0.8);
		fillShape(p, main, grad(box, P.a, P.a.darker(150)));
		// a sheen crossing every few seconds
		const double ph = std::fmod(t, 4.5) / 1.4;
		if (ph < 1) {
			p.save();
			p.setClipPath(main, Qt::IntersectClip);
			const double x = box.left() - 200 * s + (cw + 400 * s) * ph;
			QLinearGradient sh(QPointF(x - 120 * s, 0), QPointF(x + 120 * s, 0));
			sh.setColorAt(0, QColor(255, 255, 255, 0));
			sh.setColorAt(0.5, QColor(255, 255, 255, 70));
			sh.setColorAt(1, QColor(255, 255, 255, 0));
			p.setBrush(sh);
			p.drawRect(box);
			p.restore();
		}
		const QRectF blk(box.left(), box.top(), blockW + skew, h);
		const QPainterPath block = parallelogram(blk, skew);
		p.setBrush(grad(blk, P.b, mix(P.b, P.a, 0.5)));
		p.drawPath(block);
		p.setPen(QPen(alpha(white, 0.35), 2 * s));
		p.drawLine(QPointF(box.left() + skew, box.top() + 1 * s), QPointF(box.right(), box.top() + 1 * s));
		p.setPen(white);
		p.setFont(font("Sora", 30 * s, QFont::Bold));
		p.drawText(blk.adjusted(skew * 0.5 + 20 * s, 0, -skew * 0.5 - 10 * s, g.tag.isEmpty() ? 0 : -26 * s),
			   Qt::AlignCenter | Qt::TextWordWrap, ref);
		if (!g.tag.isEmpty()) {
			p.setPen(P.ref);
			p.setFont(font("DM Sans", 17 * s, QFont::Bold, 2 * s));
			p.drawText(QRectF(blk.left(), blk.bottom() - 52 * s, blk.width(), 30 * s), Qt::AlignCenter, g.tag.toUpper());
		}
		drawBody(b, QRectF(blk.right() + pad - skew * 0.3, box.center().y() - b.h / 2, tw, b.h), P.text);
		return box;
	}

	if (id == "halo") {
		const Body b0 = body(g.text, cw - 300 * s, 38, s);
		const double h = std::max(170 * s, b0.h + 2 * 40 * s);
		const double tw = cw - h - 120 * s;
		const Body b = body(g.text, tw, 38, s);
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QRectF em(box.left(), box.top(), h, h);
		for (int i = 0; i < 3; ++i) {
			const double ph = std::fmod(t * 0.5 + i / 3.0, 1.0);
			const double r = h / 2 * (1 + 0.6 * ph);
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(alpha(P.d, 0.6 * (1 - ph)), 3 * s));
			p.drawEllipse(em.center(), r, r);
		}
		const QRectF pill(box.left() + h * 0.55, box.top() + 10 * s, cw - h * 0.55, h - 20 * s);
		const QPainterPath pp2 = rounded(pill, pill.height() / 2);
		shadow(p, pp2, s);
		fillShape(p, pp2, grad(pill, alpha(mix(P.b, P.a, 0.45), 0.96), alpha(P.b, 0.96)));
		p.setPen(Qt::NoPen);
		p.setBrush(grad(em, P.a, P.c, 45));
		p.drawEllipse(em);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(alpha(white, 0.5), 2 * s));
		p.drawEllipse(em.adjusted(9 * s, 9 * s, -9 * s, -9 * s));
		const QString num = ref.contains(' ') ? ref.section(' ', -1) : ref;
		const QString book = ref.contains(' ') ? ref.section(' ', 0, -2) : QString();
		const QFont nf = fitFont(num, "Sora", QFont::Bold, 54 * s, 22 * s, QSizeF(h * 0.72, h * 0.4));
		p.setPen(white);
		p.setFont(nf);
		p.drawText(QRectF(em.left(), em.top() + h * 0.24, h, h * 0.4), Qt::AlignCenter, num);
		p.setFont(font("DM Sans", 17 * s, QFont::Bold, 1.5 * s));
		p.drawText(QRectF(em.left() + 10 * s, em.top() + h * 0.62, h - 20 * s, 30 * s), Qt::AlignCenter, book.toUpper());
		drawBody(b, QRectF(em.right() + 50 * s, box.center().y() - b.h / 2, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.d, P.b, s);
		return box;
	}

	if (id == "bulle") {
		const double pad = 56 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s, QFont::Normal);
		const double h = 46 * s + b.h + 46 * s;
		const QRectF box(x0, bottom - h - 26 * s, cw, h);
		if (!pp)
			return box.adjusted(0, 0, 0, 26 * s);
		QPainter &p = *pp;
		QPainterPath bub = rounded(box, 36 * s);
		QPainterPath tail;
		tail.moveTo(box.left() + 70 * s, box.bottom() - 2 * s);
		tail.lineTo(box.left() + 60 * s, box.bottom() + 30 * s);
		tail.lineTo(box.left() + 120 * s, box.bottom() - 2 * s);
		tail.closeSubpath();
		bub = bub.united(tail);
		shadow(p, bub, s);
		fillShape(p, bub, grad(box, P.a, P.a.darker(160), 30));
		drawBody(b, QRectF(box.left() + pad, box.top() + 46 * s, tw, b.h), P.text);
		const QFont rf = font("Sora", 24 * s, QFont::Bold, 1 * s);
		const double rw = QFontMetricsF(rf).horizontalAdvance(ref) + 56 * s;
		const QRectF small(box.right() - rw - 30 * s, box.top() - 34 * s, rw, 60 * s);
		QPainterPath sb = rounded(small, 30 * s);
		QPainterPath st;
		st.moveTo(small.right() - 60 * s, small.bottom() - 2 * s);
		st.lineTo(small.right() - 30 * s, small.bottom() + 16 * s);
		st.lineTo(small.right() - 36 * s, small.bottom() - 2 * s);
		sb = sb.united(st);
		shadow(p, sb, s, 0.6);
		p.setPen(Qt::NoPen);
		p.setBrush(white);
		p.drawPath(sb);
		p.setBrush(P.c);
		p.drawEllipse(QPointF(small.left() + 26 * s, small.center().y()), 7 * s, 7 * s);
		p.setPen(P.b);
		p.setFont(rf);
		p.drawText(small.adjusted(30 * s, 0, 0, 0), Qt::AlignCenter, ref);
		return box.adjusted(0, 0, 0, 26 * s);
	}

	if (id == "duo") {
		const double pad = 60 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double h = 44 * s + b.h + 44 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box.adjusted(0, -50 * s, 0, 0);
		QPainter &p = *pp;
		const QRectF back = box.adjusted(-16 * s, -62 * s, -60 * s, -20 * s);
		p.save();
		p.translate(back.center());
		p.rotate(-2.2);
		p.translate(-back.center());
		const QPainterPath bk = rounded(back, 30 * s);
		shadow(p, bk, s, 0.7);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(back, P.c, P.a, 0));
		p.drawPath(bk);
		refText(p, QRectF(back.left() + 44 * s, back.top() + 8 * s, back.width(), 44 * s), ref, white, s, 24);
		p.restore();
		const QPainterPath front = rounded(box, 28 * s);
		shadow(p, front, s);
		fillShape(p, front, grad(box, alpha(P.b, 0.97), alpha(mix(P.b, P.a, 0.4), 0.97), 160));
		drawBody(b, QRectF(box.left() + pad, box.top() + 44 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, white, P.b, s);
		return box.adjusted(0, -50 * s, 0, 0);
	}

	if (id == "neon") {
		const double pad = 60 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s, 26);
		const double h = 42 * s + rl + 14 * s + b.h + 42 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 26 * s);
		fillShape(p, card, alpha(P.b, 0.93));
		const double k = 0.8 + 0.2 * std::sin(t * 3.1) * std::sin(t * 1.7);
		const QColor neon = mix(P.a, P.d, 0.4);
		p.setBrush(Qt::NoBrush);
		for (int i = 3; i >= 1; --i) {
			p.setPen(QPen(alpha(neon, 0.2 * k * (4 - i)), i * 12 * s));
			p.drawPath(card);
		}
		p.setPen(QPen(alpha(white, 0.9), 2.5 * s));
		p.drawPath(card);
		const QRectF rr(box.left() + pad, box.top() + 42 * s, tw, rl);
		for (int i = 0; i < 3; ++i) {
			p.setOpacity(p.opacity() * (0.35 * k));
			refText(p, rr.translated(0, 0).adjusted(-1 * s * i, -1 * s * i, 1 * s * i, 1 * s * i), ref, neon, s, 26);
			p.setOpacity(p.opacity() / (0.35 * k));
		}
		refText(p, rr, ref, white, s, 26);
		drawBody(b, QRectF(box.left() + pad, rr.bottom() + 14 * s, tw, b.h), P.text);
		p.setPen(Qt::NoPen);
		p.setBrush(P.c);
		p.drawEllipse(QPointF(box.right() - 40 * s, box.top() + 40 * s), 7 * s * k + 2 * s, 7 * s * k + 2 * s);
		tagSticker(p, box, g.tag, P.c, white, s);
		return box;
	}

	if (id == "vague") {
		const double refW = 340 * s, pad = 50 * s;
		const double tw = W - refW - 2 * pad - 100 * s;
		const Body b = body(g.text, tw, 40, s);
		const double h = std::max(170 * s, b.h + 100 * s);
		const QRectF box(0, bottom - h, W, h + 0);
		if (!pp)
			return box;
		QPainter &p = *pp;
		auto wave = [&](double top, double amp, double phase, double per) {
			QPainterPath path;
			path.moveTo(0, box.bottom() + 400 * s);
			for (double x = 0; x <= W + 20 * s; x += 20 * s)
				path.lineTo(x, top + amp * std::sin(x / per + phase));
			path.lineTo(W, box.bottom() + 400 * s);
			path.closeSubpath();
			return path;
		};
		const QPainterPath w1 = wave(box.top() - 6 * s, 14 * s, t * 1.1 + 1.5, 210 * s);
		QLinearGradient g1(0, 0, W, 0);
		g1.setColorAt(0, alpha(P.c, 0.95));
		g1.setColorAt(1, alpha(P.a, 0.95));
		p.setPen(Qt::NoPen);
		p.setBrush(g1);
		p.drawPath(w1);
		const QPainterPath w2 = wave(box.top() + 18 * s, 12 * s, t * 0.8, 260 * s);
		QLinearGradient g2(0, 0, W, 0);
		g2.setColorAt(0, alpha(P.a, 0.97));
		g2.setColorAt(0.6, alpha(P.b, 0.97));
		g2.setColorAt(1, alpha(P.b, 0.97));
		fillShape(p, w2, g2);
		p.setPen(white);
		p.setFont(font("Sora", 34 * s, QFont::Bold));
		p.drawText(QRectF(pad + 20 * s, box.top() + 30 * s, refW, h - 50 * s), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap,
			   ref);
		p.setPen(QPen(alpha(white, 0.4), 2 * s));
		p.drawLine(QPointF(refW + pad, box.top() + 56 * s), QPointF(refW + pad, box.bottom() - 26 * s));
		drawBody(b, QRectF(refW + 2 * pad, box.top() + 18 * s + (h - 18 * s - b.h) / 2, tw, b.h), P.text);
		return box;
	}

	if (id == "constellation") {
		const double pad = 62 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s);
		const double h = 44 * s + rl + 12 * s + b.h + 44 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 30 * s);
		shadow(p, card, s);
		fillShape(p, card, grad(box, alpha(P.b, 0.97), alpha(P.a.darker(260), 0.97), 20));
		p.save();
		p.setClipPath(card, Qt::IntersectClip);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 18));
		for (double y = box.top() + 12 * s; y < box.bottom(); y += 22 * s)
			for (double x = box.left() + 12 * s; x < box.right(); x += 22 * s)
				p.drawEllipse(QPointF(x, y), 1.6 * s, 1.6 * s);
		p.restore();
		const double sx[] = {0.08, 0.27, 0.55, 0.71, 0.86, 0.95, 0.4};
		const double sy[] = {0.2, 0.85, 0.12, 0.9, 0.3, 0.75, 0.55};
		for (int i = 0; i < 7; ++i) {
			const double k = 0.25 + 0.75 * std::abs(std::sin(t * 1.4 + i * 1.3));
			p.setOpacity(p.opacity() * k);
			sparkle(p, QPointF(box.left() + cw * sx[i], box.top() + h * sy[i] + (i == 6 ? -h * 0.5 : 0)),
				(i % 3 == 0 ? 12 : 7) * s, i % 2 ? P.d : white, t * 0.3 + i);
			p.setOpacity(p.opacity() / k);
		}
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(alpha(P.a, 0.7), 2 * s));
		p.drawPath(card);
		sparkle(p, QPointF(box.left() + pad + 10 * s, box.top() + 44 * s + rl / 2), 12 * s, P.c, t);
		refText(p, QRectF(box.left() + pad + 34 * s, box.top() + 44 * s, tw, rl), ref, P.ref, s);
		drawBody(b, QRectF(box.left() + pad, box.top() + 44 * s + rl + 12 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.a, white, s);
		return box;
	}

	if (id == "decoupe") {
		const double pad = 60 * s, badge = 52 * s;
		const double tw = cw - 2 * pad - 70 * s;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s);
		const double h = 44 * s + rl + 12 * s + b.h + 44 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPointF bc(box.left() + 84 * s, box.top());
		QPainterPath card = rounded(box, 40 * s);
		QPainterPath bite;
		bite.addEllipse(bc, badge + 14 * s, badge + 14 * s);
		card = card.subtracted(bite);
		shadow(p, card, s);
		fillShape(p, card, grad(box, P.a, P.a.darker(170), 20));
		p.setPen(Qt::NoPen);
		p.setBrush(grad(QRectF(bc.x() - badge, bc.y() - badge, 2 * badge, 2 * badge), P.c, P.c.darker(130), 45));
		p.drawEllipse(bc, badge, badge);
		// an open book
		p.setPen(QPen(white, 4 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		QPainterPath book;
		book.moveTo(bc + QPointF(0, -12 * s));
		book.cubicTo(bc + QPointF(-10 * s, -20 * s), bc + QPointF(-22 * s, -18 * s), bc + QPointF(-26 * s, -14 * s));
		book.lineTo(bc + QPointF(-26 * s, 16 * s));
		book.cubicTo(bc + QPointF(-20 * s, 12 * s), bc + QPointF(-8 * s, 12 * s), bc + QPointF(0, 18 * s));
		book.cubicTo(bc + QPointF(8 * s, 12 * s), bc + QPointF(20 * s, 12 * s), bc + QPointF(26 * s, 16 * s));
		book.lineTo(bc + QPointF(26 * s, -14 * s));
		book.cubicTo(bc + QPointF(22 * s, -18 * s), bc + QPointF(10 * s, -20 * s), bc + QPointF(0, -12 * s));
		book.lineTo(bc + QPointF(0, 18 * s));
		p.drawPath(book);
		const double x = box.left() + pad + 120 * s;
		refText(p, QRectF(x, box.top() + 20 * s, tw, rl), ref, white, s);
		drawBody(b, QRectF(box.left() + pad, box.top() + 44 * s + rl + 12 * s, cw - 2 * pad, b.h), P.text);
		tagSticker(p, box, g.tag, white, P.a, s);
		return box;
	}

	if (id == "ticket") {
		const double stub = 300 * s, pad = 50 * s;
		const double tw = cw - stub - 2 * pad;
		const Body b = body(g.text, tw, 38, s, QFont::Normal);
		const double h = std::max(160 * s, b.h + 2 * 40 * s);
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		QPainterPath tk = rounded(box, 22 * s);
		QPainterPath notch;
		notch.addEllipse(QPointF(box.left() + stub, box.top()), 18 * s, 18 * s);
		notch.addEllipse(QPointF(box.left() + stub, box.bottom()), 18 * s, 18 * s);
		tk = tk.subtracted(notch);
		shadow(p, tk, s);
		p.save();
		p.setClipPath(tk, Qt::IntersectClip);
		p.setPen(Qt::NoPen);
		const QRectF st(box.left(), box.top(), stub, h);
		p.setBrush(grad(st, P.c, P.a, 60));
		p.drawRect(st);
		const QRectF mainR(box.left() + stub, box.top(), cw - stub, h);
		QLinearGradient mg(mainR.topLeft(), mainR.topRight());
		mg.setColorAt(0, QColor("#EEF3FF"));
		mg.setColorAt(1, Qt::white);
		p.setBrush(mg);
		p.drawRect(mainR);
		p.restore();
		p.setPen(QPen(alpha(P.b, 0.35), 2.5 * s, Qt::DashLine));
		p.drawLine(QPointF(box.left() + stub, box.top() + 24 * s), QPointF(box.left() + stub, box.bottom() - 24 * s));
		p.setPen(white);
		p.setFont(font("Sora", 32 * s, QFont::Bold));
		p.drawText(st.adjusted(20 * s, 0, -20 * s, g.tag.isEmpty() ? 0 : -24 * s), Qt::AlignCenter | Qt::TextWordWrap, ref);
		if (!g.tag.isEmpty()) {
			p.setFont(font("DM Sans", 16 * s, QFont::Bold, 2 * s));
			p.drawText(QRectF(st.left(), st.bottom() - 46 * s, stub, 24 * s), Qt::AlignCenter, g.tag.toUpper());
		}
		drawBody(b, QRectF(mainR.left() + pad, box.center().y() - b.h / 2, tw, b.h),
			 pick(Role::Text, kNight) == Qt::white ? kNight : pick(Role::Text, kNight));
		return box;
	}

	if (id == "orbite") {
		const double pad = 56 * s, em = 120 * s;
		const double tw = cw - em / 2 - 2 * pad - 30 * s;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s);
		const double h = std::max(em + 30 * s, 40 * s + rl + 12 * s + b.h + 40 * s);
		const QRectF box(x0 + em / 2, bottom - h, cw - em / 2, h);
		if (!pp)
			return box.adjusted(-em / 2, 0, 0, 0);
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 26 * s);
		shadow(p, card, s);
		fillShape(p, card, grad(box, alpha(mix(P.b, P.a, 0.45), 0.97), alpha(P.b, 0.97), 0));
		const QPointF c(box.left(), box.center().y());
		p.setPen(Qt::NoPen);
		p.setBrush(grad(QRectF(c.x() - em / 2, c.y() - em / 2, em, em), P.a, P.d, 45));
		p.drawEllipse(c, em / 2, em / 2);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(alpha(white, 0.6), 2 * s));
		p.drawEllipse(c, em / 2 + 16 * s, em / 2 + 16 * s);
		const double a = t * 1.6;
		p.setPen(Qt::NoPen);
		p.setBrush(P.c);
		p.drawEllipse(c + QPointF(std::cos(a), std::sin(a)) * (em / 2 + 16 * s), 9 * s, 9 * s);
		p.setBrush(white);
		p.drawEllipse(c + QPointF(std::cos(a + kPi), std::sin(a + kPi)) * (em / 2 + 16 * s), 5 * s, 5 * s);
		sparkle(p, c, 30 * s, white, t * 0.4);
		const double x = box.left() + em / 2 + pad;
		refText(p, QRectF(x, box.top() + 40 * s, tw, rl), ref, P.ref, s);
		drawBody(b, QRectF(x, box.top() + 40 * s + rl + 12 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, P.c, white, s);
		return box.adjusted(-em / 2, 0, 0, 0);
	}

	if (id == "lumiere") {
		const double pad = 64 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s, QFont::Normal);
		const double rl = refLine(s);
		const double h = 44 * s + rl + 12 * s + b.h + 44 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 30 * s);
		shadow(p, card, s, 1.2);
		QLinearGradient lg(box.topLeft(), box.topRight());
		lg.setColorAt(0, alpha(P.a, 0.95));
		lg.setColorAt(0.06, QColor("#DCE6FF"));
		lg.setColorAt(0.4, Qt::white);
		lg.setColorAt(1, QColor("#F4F7FF"));
		fillShape(p, card, lg);
		const double ph = std::fmod(t, 5.0) / 1.6;
		if (ph < 1) {
			p.save();
			p.setClipPath(card, Qt::IntersectClip);
			const double x = box.left() - 200 * s + (cw + 400 * s) * ph;
			QPainterPath band = parallelogram(QRectF(x - 60 * s, box.top(), 140 * s, h), 60 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 150));
			p.drawPath(band);
			p.restore();
		}
		refText(p, QRectF(box.left() + pad, box.top() + 44 * s, tw, rl), ref, P.a, s);
		const QColor dark = pick(Role::Text, kNight) == Qt::white ? kNight : pick(Role::Text, kNight);
		drawBody(b, QRectF(box.left() + pad, box.top() + 44 * s + rl + 12 * s, tw, b.h), dark);
		tagSticker(p, box, g.tag, P.c, white, s);
		return box;
	}

	if (id == "rayures") {
		const double pad = 60 * s, tw = cw - 2 * pad, strip = 60 * s;
		const Body b = body(g.text, tw, 40, s);
		const double h = strip + 34 * s + b.h + 40 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath card = rounded(box, 26 * s);
		shadow(p, card, s);
		fillShape(p, card, alpha(P.b, 0.97));
		p.save();
		QPainterPath top;
		top.addRect(QRectF(box.left(), box.top(), cw, strip));
		p.setClipPath(card.intersected(top), Qt::IntersectClip);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(QRectF(box.left(), box.top(), cw, strip), P.a, P.a.darker(140)));
		p.drawRect(QRectF(box.left(), box.top(), cw, strip));
		const double off = std::fmod(t * 40 * s, 44 * s);
		p.setBrush(alpha(P.c, 0.85));
		for (double x = box.left() - 80 * s + off; x < box.right() + 40 * s; x += 44 * s) {
			QPainterPath stp = parallelogram(QRectF(x, box.top(), 40 * s, strip), 28 * s);
			p.drawPath(stp);
		}
		p.restore();
		const QFont rf = font("Sora", 24 * s, QFont::Bold, 3 * s);
		const double rw = QFontMetricsF(rf).horizontalAdvance(ref.toUpper()) + 40 * s;
		const QRectF chip(box.left() + pad - 20 * s, box.top() + 9 * s, rw, strip - 18 * s);
		p.setBrush(P.b);
		p.drawRoundedRect(chip, chip.height() / 2, chip.height() / 2);
		p.setPen(white);
		p.setFont(rf);
		p.drawText(chip, Qt::AlignCenter, ref.toUpper());
		drawBody(b, QRectF(box.left() + pad, box.top() + strip + 34 * s, tw, b.h), P.text);
		if (!g.tag.isEmpty()) {
			const QFont tf = font("DM Sans", 17 * s, QFont::Bold, 2 * s);
			const double ttw = QFontMetricsF(tf).horizontalAdvance(g.tag.toUpper()) + 34 * s;
			const QRectF tc(box.right() - pad - ttw + 20 * s, box.top() + 13 * s, ttw, strip - 26 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(white);
			p.drawRoundedRect(tc, tc.height() / 2, tc.height() / 2);
			p.setPen(P.b);
			p.setFont(tf);
			p.drawText(tc, Qt::AlignCenter, g.tag.toUpper());
		}
		return box;
	}

	if (id == "blob") {
		const double pad = 66 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const double rl = refLine(s);
		const double h = 46 * s + rl + 12 * s + b.h + 46 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath b1 = blob(QPointF(box.left() + 40 * s, box.top() + 10 * s), 120 * s, t, 0);
		const QPainterPath b2 = blob(QPointF(box.right() - 60 * s, box.bottom() - 10 * s), 140 * s, t, 2.3);
		p.setPen(Qt::NoPen);
		p.setBrush(grad(b1.boundingRect(), P.d, P.a, 45));
		p.drawPath(b1);
		p.setBrush(grad(b2.boundingRect(), P.c, P.a, 45));
		p.drawPath(b2);
		const QPainterPath card = rounded(box, 44 * s);
		fillShape(p, card, grad(box, alpha(P.b, 0.92), alpha(mix(P.b, P.c, 0.3), 0.92), 20));
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QColor(255, 255, 255, 40), 1.5 * s));
		p.drawPath(card);
		refText(p, QRectF(box.left() + pad, box.top() + 46 * s, tw, rl), ref, P.ref, s);
		drawBody(b, QRectF(box.left() + pad, box.top() + 46 * s + rl + 12 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, white, P.b, s);
		return box;
	}

	if (id == "titre_geant") {
		const double pad = 52 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 36, s, QFont::Normal);
		const QFont big = fitFont(ref, "Sora", QFont::ExtraBold, 112 * s, 40 * s, QSizeF(cw * 0.9, 150 * s));
		const QFontMetricsF fm(big);
		const double th = fm.ascent() * 0.92;
		const double ch = 36 * s + b.h + 36 * s;
		const QRectF card(x0, bottom - ch, cw, ch);
		const QRectF box(x0, card.top() - th + 26 * s, cw, ch + th - 26 * s);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const QPainterPath cp = rounded(card, 26 * s);
		shadow(p, cp, s);
		fillShape(p, cp, grad(card, QColor(255, 255, 255, 245), QColor("#E6EDFF"), 0));
		QPainterPath title;
		title.addText(QPointF(card.left() + 30 * s, card.top() + 26 * s), big, ref);
		const QRectF tb = title.boundingRect();
		p.save();
		p.translate(4 * s, 6 * s);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 90));
		p.drawPath(title);
		p.restore();
		QLinearGradient tg(tb.topLeft(), tb.topRight());
		const double sh = 0.5 + 0.5 * std::sin(t * 0.8);
		tg.setColorAt(0, P.a);
		tg.setColorAt(0.4 + 0.2 * sh, P.d);
		tg.setColorAt(1, P.c);
		p.setPen(QPen(white, 3 * s));
		p.setBrush(tg);
		p.drawPath(title);
		const QColor dark = pick(Role::Text, kNight) == Qt::white ? kNight : pick(Role::Text, kNight);
		drawBody(b, QRectF(card.left() + pad, card.top() + 36 * s, tw, b.h), dark);
		if (!g.tag.isEmpty())
			sticker(p, QPointF(card.right() - 130 * s, card.top() - 6 * s), g.tag, P.c, white, s, 6);
		return box;
	}

	// relief: three stacked layers
	{
		const double pad = 60 * s, tw = cw - 2 * pad;
		const Body b = body(g.text, tw, 40, s);
		const QFont cf = font("Sora", 21 * s, QFont::Bold, 2.5 * s);
		const double h = 40 * s + 44 * s + 16 * s + b.h + 42 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!pp)
			return box;
		QPainter &p = *pp;
		const double k = 1 + 0.25 * std::sin(t * 1.5);
		p.setPen(Qt::NoPen);
		const QRectF l2 = box.translated(36 * s * k, -30 * s * k), l1 = box.translated(18 * s * k, -15 * s * k);
		p.setBrush(grad(l2, P.c, P.c.darker(140)));
		p.drawRoundedRect(l2, 28 * s, 28 * s);
		p.setBrush(grad(l1, P.a, P.d));
		p.drawRoundedRect(l1, 28 * s, 28 * s);
		const QPainterPath card = rounded(box, 28 * s);
		fillShape(p, card, grad(box, alpha(P.b, 0.98), alpha(mix(P.b, P.a, 0.5), 0.98), 90));
		const double cwid = QFontMetricsF(cf).horizontalAdvance(ref.toUpper()) + 44 * s;
		const QRectF chip(box.left() + pad, box.top() + 40 * s, cwid, 44 * s);
		p.setBrush(grad(chip, P.d, P.a));
		p.drawRoundedRect(chip, 22 * s, 22 * s);
		p.setPen(P.b);
		p.setFont(cf);
		p.drawText(chip, Qt::AlignCenter, ref.toUpper());
		drawBody(b, QRectF(box.left() + pad, chip.bottom() + 16 * s, tw, b.h), P.text);
		tagSticker(p, box, g.tag, white, P.b, s);
		return box;
	}
}

} // namespace hstyle
