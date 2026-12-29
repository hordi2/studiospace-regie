#include "habillagestyles.h"
#include "ui/i18n.h"
#include "edit/mediareader.h"
#include "edit/editproject.h"
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QMutex>
#include <memory>
#include <QFontMetricsF>
#include <QHash>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QTime>
#include <QTransform>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kPi = 3.14159265358979323846;
}

namespace hdraw {

namespace {
double g_clock = 0;
double g_phase = 1;
const Perso *g_perso = nullptr;
} // namespace

const QColor kBlue("#1A5BFF");
const QColor kNight("#070B24");
const QColor kNightLight("#0D1846");
const QColor kSky("#7EA6FF");
const QColor kRed("#FF3D57");

float ease(float a) { return 1.f - std::pow(1.f - std::clamp(a, 0.f, 1.f), 3.f); }

QFont font(const char *family, double px, QFont::Weight w, double spacing)
{
	QFont f((g_perso && !g_perso->police.isEmpty()) ? g_perso->police : QString::fromUtf8(family));
	if (g_perso && g_perso->texte != 100)
		px *= std::clamp(g_perso->texte, 30, 300) / 100.0;
	f.setPixelSize(std::max(1, int(std::lround(px))));
	if (g_perso && g_perso->graisse > 0) {
		static const QFont::Weight ws[] = {QFont::Normal, QFont::Light, QFont::Normal, QFont::Bold, QFont::Black};
		w = ws[std::clamp(g_perso->graisse, 0, 4)];
	}
	f.setWeight(w);
	if (g_perso && g_perso->italique)
		f.setItalic(true);
	if (spacing != 0)
		f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
	f.setHintingPreference(QFont::PreferNoHinting);
	return f;
}

double wrapHeight(const QString &text, const QFont &f, double width, int *lines)
{
	QTextLayout layout(text, f);
	QTextOption opt;
	opt.setWrapMode(QTextOption::WordWrap);
	layout.setTextOption(opt);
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

namespace {
QString g_tmId;
double g_tmProg = 1;
bool g_tmIn = true;

double clampd(double a) { return std::clamp(a, 0.0, 1.0); }
double eOut(double a) { return 1 - std::pow(1 - clampd(a), 3); }
double backOut(double a)
{
	a = clampd(a);
	const double c1 = 1.70158, c3 = c1 + 1;
	return 1 + c3 * std::pow(a - 1, 3) + c1 * std::pow(a - 1, 2);
}
double bounceOut(double x)
{
	x = clampd(x);
	const double n1 = 7.5625, d1 = 2.75;
	if (x < 1 / d1)
		return n1 * x * x;
	if (x < 2 / d1) {
		x -= 1.5 / d1;
		return n1 * x * x + 0.75;
	}
	if (x < 2.5 / d1) {
		x -= 2.25 / d1;
		return n1 * x * x + 0.9375;
	}
	x -= 2.625 / d1;
	return n1 * x * x + 0.984375;
}
uint32_t hash(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352d;
	x ^= x >> 15;
	x *= 0x846ca68b;
	x ^= x >> 16;
	return x;
}

enum class Unit { Word, Letter, Line };
Unit unitOf(const QString &id)
{
	if (id.startsWith("lettres") || id == "machine" || id == "espacement")
		return Unit::Letter;
	if (id.startsWith("lignes"))
		return Unit::Line;
	return Unit::Word;
}

// Text drawn piece by piece: each word (or letter, or line) has its own
// moment and its own movement.
void drawMoving(QPainter &p, const QString &text, const QFont &f, const QRectF &box, bool center, double opacity)
{
	QTextLayout layout(text, f);
	QTextOption opt;
	opt.setAlignment(center ? Qt::AlignHCenter : Qt::AlignLeft);
	opt.setWrapMode(QTextOption::WordWrap);
	layout.setTextOption(opt);
	layout.beginLayout();
	const double lh = QFontMetricsF(f).lineSpacing();
	double y = 0;
	struct Piece {
		QString s;
		QRectF r; // in box coordinates
		int line;
	};
	QVector<Piece> pieces;
	const Unit unit = unitOf(g_tmId);
	int lineNo = 0;
	QVector<QTextLine> lines;
	while (true) {
		QTextLine line = layout.createLine();
		if (!line.isValid())
			break;
		line.setLineWidth(box.width());
		line.setPosition(QPointF(0, y));
		y += lh;
		lines << line;
	}
	layout.endLayout();
	for (const QTextLine &line : lines) {
		const int a = line.textStart(), b = a + line.textLength();
		if (unit == Unit::Line) {
			const QString s = text.mid(a, b - a).trimmed();
			const int lead = text.mid(a, b - a).indexOf(s);
			const double x0 = line.cursorToX(a + std::max(0, lead));
			pieces.push_back({s, QRectF(x0, line.y(), line.naturalTextWidth(), lh), lineNo});
		} else {
			int i = a;
			while (i < b) {
				if (text[i].isSpace()) {
					++i;
					continue;
				}
				int j = i + 1;
				if (unit == Unit::Word)
					while (j < b && !text[j].isSpace())
						++j;
				const double x0 = line.cursorToX(i), x1 = line.cursorToX(j);
				pieces.push_back({text.mid(i, j - i), QRectF(x0, line.y(), x1 - x0, lh), lineNo});
				i = j;
			}
		}
		++lineNo;
	}
	const int n = int(pieces.size());
	if (!n)
		return;
	const QString id = g_tmId.isEmpty() ? QStringLiteral("fondu_mots") : g_tmId;
	// Order in which the pieces move.
	QVector<double> order(n);
	for (int i = 0; i < n; ++i) {
		double k = double(i) / std::max(1, n - 1);
		if (id == "aleatoire")
			k = (hash(uint32_t(i) * 2654435761u + 7) % 1000) / 999.0;
		else if (id == "centre")
			k = std::abs(i - (n - 1) / 2.0) / std::max(1.0, (n - 1) / 2.0);
		order[i] = k;
	}
	const double spread = unit == Unit::Line ? 0.55 : (unit == Unit::Letter ? 0.8 : 0.7);
	const QFontMetricsF fm(f);
	const QColor textColor = p.pen().color();
	const QColor accent = pick(Role::Accent, kBlue);
	p.save();
	p.setFont(f);
	for (int i = 0; i < n; ++i) {
		const Piece &pc = pieces[i];
		// This piece's own progress, 0 = not there, 1 = in place.
		double u;
		if (g_tmIn)
			u = clampd((g_tmProg * (1 + spread) - order[i] * spread));
		else // going out: the first pieces leave first
			u = 1 - clampd(((1 - g_tmProg) * (1 + spread) - order[i] * spread));
		if (u <= 0)
			continue;
		const double e = eOut(u);
		const QPointF base(box.left() + pc.r.left(), box.top() + pc.r.top() + fm.ascent());
		const QPointF mid(box.left() + pc.r.center().x(), box.top() + pc.r.center().y());
		double op = e, dx = 0, dy = 0, sc = 1, rot = 0, spacing = 0;
		QColor col = textColor;
		bool clipLine = false;
		if (id == "montent") {
			dy = (1 - e) * lh * 0.7;
		} else if (id == "descendent") {
			dy = -(1 - e) * lh * 0.7;
		} else if (id == "gauche") {
			dx = -(1 - e) * lh * 1.2;
		} else if (id == "droite") {
			dx = (1 - e) * lh * 1.2;
		} else if (id == "zoom") {
			sc = 0.2 + 0.8 * backOut(u);
			op = std::min(1.0, u * 2.5);
		} else if (id == "retrecir") {
			sc = 1 + (1 - e) * 1.4;
			op = e;
		} else if (id == "rebond") {
			dy = -(1 - bounceOut(u)) * lh * 1.1;
			op = std::min(1.0, u * 4);
		} else if (id == "rotation") {
			rot = -(1 - e) * 35;
			op = e;
		} else if (id == "vague") {
			dy = (1 - e) * lh * 0.5 - std::sin(u * 3.14159) * lh * 0.3;
		} else if (id == "lettres_fondu" || id == "aleatoire" || id == "centre") {
			op = e;
		} else if (id == "machine") {
			op = u > 0.35 ? 1 : 0;
		} else if (id == "lettres_tombent") {
			dy = -(1 - bounceOut(u)) * lh * 0.9;
			op = std::min(1.0, u * 3);
		} else if (id == "lignes_glissent") {
			dx = -(1 - e) * lh * 2.5;
		} else if (id == "lignes_masque") {
			dy = (1 - e) * lh;
			op = 1;
			clipLine = true;
		} else if (id == "surligneur") {
			// a coloured bar sweeps the word, the word stays behind it
			const QRectF wr(box.left() + pc.r.left() - 4, box.top() + pc.r.top() + lh * 0.12, pc.r.width() + 8, lh * 0.8);
			const double grow = clampd(u * 2), shrink = clampd(u * 2 - 1);
			if (shrink < 1) {
				p.setPen(Qt::NoPen);
				p.setBrush(accent);
				p.drawRect(QRectF(wr.left() + wr.width() * shrink, wr.top(), wr.width() * (grow - shrink), wr.height()));
			}
			op = shrink > 0 ? 1 : 0;
		} else if (id == "couleur") {
			op = std::min(1.0, u * 3);
			const double k = clampd(u * 1.4 - 0.4);
			col = QColor::fromRgbF(accent.redF() + (textColor.redF() - accent.redF()) * k,
					       accent.greenF() + (textColor.greenF() - accent.greenF()) * k,
					       accent.blueF() + (textColor.blueF() - accent.blueF()) * k, textColor.alphaF());
		} else if (id == "espacement") {
			dx = (order[i] - 0.5) * (1 - e) * lh * 6;
			op = e;
		} else if (id == "flou") { // soft: several faint copies coming together
			op = e;
			spacing = (1 - e);
		} else { // fondu_mots
			op = e;
			dy = (1 - e) * lh * 0.15;
		}
		if (op <= 0)
			continue;
		p.save();
		p.setOpacity(p.opacity() * opacity * op);
		if (clipLine)
			p.setClipRect(QRectF(box.left() - 8, box.top() + pc.r.top(), box.width() + 16, lh), Qt::IntersectClip);
		p.translate(dx, dy);
		if (sc != 1 || rot != 0) {
			p.translate(mid);
			p.rotate(rot);
			p.scale(sc, sc);
			p.translate(-mid);
		}
		p.setPen(col);
		if (spacing > 0) {
			const double d = spacing * lh * 0.35;
			p.setOpacity(p.opacity() * 0.4);
			p.drawText(base + QPointF(-d, 0), pc.s);
			p.drawText(base + QPointF(d, 0), pc.s);
			p.setOpacity(p.opacity() / 0.4);
		}
		p.drawText(base, pc.s);
		p.restore();
	}
	p.restore();
}
} // namespace

const QVector<TextAnim> &textAnimations()
{
	static const QVector<TextAnim> list = {
		{"", T("Mot par mot, en fondu")},
		{"montent", T("Les mots montent")},
		{"descendent", T("Les mots descendent")},
		{"gauche", T("Les mots arrivent de la gauche")},
		{"droite", T("Les mots arrivent de la droite")},
		{"zoom", T("Les mots grandissent")},
		{"retrecir", T("Les mots rétrécissent")},
		{"rebond", T("Les mots rebondissent")},
		{"rotation", T("Les mots pivotent")},
		{"vague", T("Vague de mots")},
		{"aleatoire", T("Mots dans le désordre")},
		{"centre", T("Du centre vers les bords")},
		{"surligneur", T("Surligneur")},
		{"couleur", T("Les mots s'allument en couleur")},
		{"flou", T("Les mots se rejoignent")},
		{"lettres_fondu", T("Lettre par lettre")},
		{"machine", T("Machine à écrire")},
		{"lettres_tombent", T("Les lettres tombent")},
		{"espacement", T("Les lettres se rassemblent")},
		{"lignes_glissent", T("Ligne par ligne, en glissant")},
		{"lignes_masque", T("Ligne par ligne, par le bas")},
	};
	return list;
}

void setTextMotion(const QString &id, double progress, bool entering)
{
	g_tmId = id;
	g_tmProg = std::clamp(progress, 0.0, 1.0);
	g_tmIn = entering;
}

void clearTextMotion()
{
	g_tmId.clear();
	g_tmProg = 1;
}

void drawWrapped(QPainter &p, const QString &text, const QFont &f, const QRectF &box, bool center, const Reveal &r)
{
	if (r.opacity <= 0 || r.chars <= 0 || r.lines <= 0)
		return;
	if (g_tmProg < 1 && r.chars >= 1 && r.lines >= 1) {
		if (g_tmProg > 0 || !g_tmIn)
			drawMoving(p, text, f, box, center, r.opacity);
		return;
	}
	QTextLayout layout(text, f);
	QTextOption opt;
	opt.setAlignment(center ? Qt::AlignHCenter : Qt::AlignLeft);
	opt.setWrapMode(QTextOption::WordWrap);
	layout.setTextOption(opt);
	// Letters not written yet keep their place but stay invisible, so the
	// lines do not jump while the verse is being written.
	if (r.chars < 1) {
		int shown = int(std::lround(text.size() * r.chars));
		if (r.words) {
			const QStringList words = text.split(' ');
			const int n = int(std::ceil(words.size() * r.chars));
			shown = 0;
			for (int i = 0; i < n && i < words.size(); ++i)
				shown += int(words[i].size()) + 1;
		}
		QTextLayout::FormatRange hidden;
		hidden.start = std::min(int(text.size()), shown);
		hidden.length = int(text.size()) - hidden.start;
		hidden.format.setForeground(Qt::transparent);
		layout.setFormats({hidden});
	}
	layout.beginLayout();
	double y = 0;
	const double lh = QFontMetricsF(f).lineSpacing();
	int count = 0;
	while (true) {
		QTextLine line = layout.createLine();
		if (!line.isValid())
			break;
		line.setLineWidth(box.width());
		line.setPosition(QPointF(0, y));
		y += lh;
		++count;
	}
	layout.endLayout();
	p.save();
	p.setOpacity(p.opacity() * r.opacity);
	if (r.lines < 1) {
		// Line after line, each one rising from its baseline.
		const double shownLines = count * r.lines;
		p.setClipRect(QRectF(box.left() - 4, box.top() - 4, box.width() + 8, shownLines * lh + 4),
			      Qt::IntersectClip);
	}
	layout.draw(&p, box.topLeft());
	p.restore();
}

QFont fitFont(const QString &text, const char *family, QFont::Weight w, double maxPx, double minPx, const QSizeF &box)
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

void sticker(QPainter &p, const QPointF &center, const QString &text, const QColor &bg, const QColor &fg, double s,
	     double angle)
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


namespace {
QImage persoImage(const QString &file)
{
	static QHash<QString, QImage> cache;
	auto it = cache.find(file);
	if (it == cache.end())
		it = cache.insert(file, QImage(file));
	return *it;
}
} // namespace

bool isVideoFile(const QString &file)
{
	static const QStringList ext = {"mp4", "mov", "m4v", "webm", "mkv", "avi"};
	return ext.contains(QFileInfo(file).suffix().toLower());
}

QImage videoFrame(const QString &file, int w, int h)
{
	if (!isVideoFile(file) || w < 2 || h < 2)
		return QImage();
	struct Loop {
		edit::VideoReader reader;
		qint64 durationMs = 0;
		QSize size;
	};
	static QMutex mx;
	static QHash<QString, std::shared_ptr<Loop>> loops;
	QMutexLocker lock(&mx);
	std::shared_ptr<Loop> &l = loops[file];
	if (!l) {
		l = std::make_shared<Loop>();
		edit::Media m;
		if (!edit::probe(file, m) || !l->reader.open(file))
			return QImage();
		l->durationMs = std::max<qint64>(500, m.durationMs);
		l->size = QSize(m.width, m.height);
	}
	if (!l->reader.isOpen() || l->size.isEmpty())
		return QImage();
	// Fit inside w×h keeping its shape, no bigger than the file.
	const double k = std::min({double(w) / l->size.width(), double(h) / l->size.height(), 1.0});
	const int fw = std::max(2, int(l->size.width() * k)) & ~1, fh = std::max(2, int(l->size.height() * k)) & ~1;
	const double ms = std::fmod(std::max(0.0, g_clock) * 1000.0, double(l->durationMs - 40));
	return l->reader.frameAt(ms, fw, fh);
}

void setClock(double seconds) { g_clock = seconds; }
double clock() { return g_clock; }
void setPhase(double a) { g_phase = std::clamp(a, 0.0, 1.0); }
double phase() { return g_phase; }
void setPerso(const Perso *p) { g_perso = p; }
const Perso *perso() { return g_perso; }
PersoScope::PersoScope(const Perso *p) : prev(g_perso) { g_perso = (p && !p->isEmpty()) ? p : nullptr; }
PersoScope::~PersoScope() { g_perso = prev; }

QColor pick(Role role, const QColor &def)
{
	if (!g_perso)
		return def;
	QColor c;
	switch (role) {
	case Role::Fill: c = g_perso->fill; break;
	case Role::Fill2: c = g_perso->fill2; break;
	case Role::Accent: c = g_perso->accent; break;
	case Role::Accent2: c = g_perso->accent2; break;
	case Role::Light: c = g_perso->light; break;
	case Role::Text: c = g_perso->text; break;
	case Role::Ref: c = g_perso->ref; break;
	}
	return c.isValid() ? c : def;
}

void fillShape(QPainter &p, const QPainterPath &path, const QBrush &def, bool accent)
{
	p.save();
	p.setPen(Qt::NoPen);
	const QString fond = g_perso ? g_perso->fond : QString();
	if (accent || fond.isEmpty()) {
		p.setBrush(def);
		p.drawPath(path);
	} else if (fond == "transparent") {
		// nothing: the text sits on the picture
	} else if (fond == "couleur") {
		p.setBrush(pick(Role::Fill, def.color().isValid() ? def.color() : kNight));
		p.drawPath(path);
	} else if (fond == "degrade") {
		const QRectF r = path.boundingRect();
		QLinearGradient g(r.topLeft(), r.bottomRight());
		g.setColorAt(0, pick(Role::Fill, kNight));
		g.setColorAt(1, pick(Role::Fill2, kBlue));
		p.setBrush(g);
		p.drawPath(path);
	} else if (fond == "image" || fond == "video") {
		const QRectF br = path.boundingRect();
		const QImage img = fond == "video" ? videoFrame(g_perso->image, int(br.width() * 1.6), int(br.height() * 1.6))
						   : persoImage(g_perso->image);
		const QRectF r = path.boundingRect();
		p.setClipPath(path, Qt::IntersectClip);
		if (img.isNull()) {
			p.fillRect(r, def);
		} else {
			// cover the shape, keep proportions
			const double k = std::max(r.width() / img.width(), r.height() / img.height());
			const QSizeF sz(img.width() * k, img.height() * k);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			p.drawImage(QRectF(r.center() - QPointF(sz.width() / 2, sz.height() / 2), sz), img);
			p.fillRect(r, QColor(0, 0, 0, fond == "video" ? 140 : 90)); // keeps the text readable (more on moving pictures)
		}
	} else {
		p.setBrush(def);
		p.drawPath(path);
	}
	p.restore();
}

QString fontsFolder()
{
	return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/polices";
}

void loadUserFonts()
{
	const QDir dir(fontsFolder());
	for (const QString &f : dir.entryList({"*.ttf", "*.otf", "*.TTF", "*.OTF"}, QDir::Files))
		QFontDatabase::addApplicationFont(dir.filePath(f));
}

QString importFont(const QString &file)
{
	QDir().mkpath(fontsFolder());
	const QString dest = QDir(fontsFolder()).filePath(QFileInfo(file).fileName());
	if (QFileInfo(dest) != QFileInfo(file)) {
		QFile::remove(dest);
		if (!QFile::copy(file, dest))
			return {};
	}
	const int id = QFontDatabase::addApplicationFont(dest);
	const QStringList fams = id >= 0 ? QFontDatabase::applicationFontFamilies(id) : QStringList();
	return fams.isEmpty() ? QString() : fams.first();
}

} // namespace hdraw

bool Perso::isEmpty() const
{
	return !fill.isValid() && !fill2.isValid() && !accent.isValid() && !accent2.isValid() && !light.isValid() &&
	       !text.isValid() && !ref.isValid() && fond.isEmpty() && icone.isEmpty() && police.isEmpty() && echelle == 100 && texte == 100 && graisse == 0 && !italique &&
	       dx == 0 && dy == 0 && angle == 0 && msIn == 0 && msOut == 0;
}

QJsonObject Perso::toJson() const
{
	QJsonObject o;
	auto col = [&](const char *k, const QColor &c) {
		if (c.isValid())
			o[k] = c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb);
	};
	col("fond1", fill);
	col("fond2", fill2);
	col("accent", accent);
	col("accent2", accent2);
	col("clair", light);
	col("texte", text);
	col("reference", ref);
	if (!fond.isEmpty())
		o["fond"] = fond;
	if (!image.isEmpty())
		o["image"] = image;
	if (!icone.isEmpty())
		o["icone"] = icone;
	if (!police.isEmpty())
		o["police"] = police;
	if (echelle != 100)
		o["echelle"] = echelle;
	if (texte != 100)
		o["texte"] = texte;
	if (graisse)
		o["graisse"] = graisse;
	if (italique)
		o["italique"] = true;
	if (dx)
		o["dx"] = dx;
	if (dy)
		o["dy"] = dy;
	if (angle)
		o["angle"] = angle;
	if (msIn)
		o["msEntree"] = msIn;
	if (msOut)
		o["msSortie"] = msOut;
	return o;
}

Perso Perso::fromJson(const QJsonObject &o)
{
	Perso p;
	auto col = [&](const char *k) { return o.contains(k) ? QColor(o[k].toString()) : QColor(); };
	p.fill = col("fond1");
	p.fill2 = col("fond2");
	p.accent = col("accent");
	p.accent2 = col("accent2");
	p.light = col("clair");
	p.text = col("texte");
	p.ref = col("reference");
	p.fond = o["fond"].toString();
	p.image = o["image"].toString();
	p.icone = o["icone"].toString();
	p.police = o["police"].toString();
	p.echelle = o["echelle"].toInt(100);
	p.texte = o["texte"].toInt(100);
	p.graisse = o["graisse"].toInt(0);
	p.italique = o["italique"].toBool(false);
	p.dx = o["dx"].toInt();
	p.dy = o["dy"].toInt();
	p.angle = o["angle"].toInt();
	p.msIn = o["msEntree"].toInt();
	p.msOut = o["msSortie"].toInt();
	return p;
}

using namespace hdraw;

namespace hstyle {

namespace {

double clamp01(double a) { return std::clamp(a, 0.0, 1.0); }
double easeOut(double a) { return 1 - std::pow(1 - clamp01(a), 3); }
double easeInOut(double a)
{
	a = clamp01(a);
	return a < 0.5 ? 4 * a * a * a : 1 - std::pow(-2 * a + 2, 3) / 2;
}
double backOut(double a)
{
	a = clamp01(a);
	const double c1 = 1.70158, c3 = c1 + 1;
	return 1 + c3 * std::pow(a - 1, 3) + c1 * std::pow(a - 1, 2);
}
double elasticOut(double a)
{
	a = clamp01(a);
	if (a == 0 || a == 1)
		return a;
	return std::pow(2, -10 * a) * std::sin((a * 10 - 0.75) * (2 * kPi / 3)) + 1;
}
double bounceOut(double a)
{
	a = clamp01(a);
	const double n1 = 7.5625, d1 = 2.75;
	if (a < 1 / d1)
		return n1 * a * a;
	if (a < 2 / d1) {
		a -= 1.5 / d1;
		return n1 * a * a + 0.75;
	}
	if (a < 2.5 / d1) {
		a -= 2.25 / d1;
		return n1 * a * a + 0.9375;
	}
	a -= 2.625 / d1;
	return n1 * a * a + 0.984375;
}

void scaleAround(QPainter &p, const QPointF &c, double sx, double sy)
{
	p.translate(c);
	p.scale(std::max(0.001, sx), std::max(0.001, sy));
	p.translate(-c);
}

} // namespace

const QVector<Anim> &animations()
{
	static const QVector<Anim> list = {
		{"fondu", T("Fondu"), 600},
		{"bas", T("Glisse du bas"), 550},
		{"gauche", T("Arrive de la gauche"), 650},
		{"droite", T("Arrive de la droite"), 650},
		{"chute", T("Tombe et rebondit"), 900},
		{"zoom", T("Zoom avant"), 600},
		{"recul", T("Zoom arrière"), 650},
		{"rebond", T("Élastique"), 1000},
		{"rideau", T("Rideau qui s'ouvre"), 700},
		{"volet_bas", T("Volet du bas"), 650},
		{"balayage", T("Balayage gauche → droite"), 700},
		{"balayage_inverse", T("Balayage droite → gauche"), 700},
		{"diagonale", T("Diagonale"), 750},
		{"iris", T("Cercle qui s'ouvre"), 750},
		{"bascule", T("Bascule 3D"), 750},
		{"rotation", T("Rotation légère"), 700},
		{"machine", T("Machine à écrire"), 2400},
		{"mots", T("Mot par mot"), 1900},
		{"lignes", T("Ligne par ligne"), 1500},
		{"eclat", T("Éclat de lumière"), 800},
		{"ruban", T("Ruban bleu qui traverse"), 1000},
		{"etirement", T("Étirement"), 600},
		{"depliage", T("Dépliage"), 650},
		{"elastique", T("Élastique de côté"), 1000},
		{"traine", T("Glissé avec traîne"), 700},
		{"sticker", T("Sticker qui se colle"), 750},
		{"volet_bleu", T("Volet bleu"), 1000},
		{"reference", T("Référence d'abord, puis le texte"), 1400},
		{"respiration", T("Respiration"), 900},
		{"ascension", T("Ascension douce"), 1500},
	};
	return list;
}

int animMs(const QString &id, int fallback)
{
	for (const Anim &a : animations())
		if (a.id == id)
			return a.ms;
	return fallback;
}

AnimState applyAnim(QPainter &p, const QString &id, double a, const QRectF &box, const QSizeF &canvas, double s)
{
	AnimState st;
	a = clamp01(a);
	const double eo = easeOut(a);
	const QPointF c = box.center();
	const QRectF wide = box.adjusted(-60 * s, -60 * s, 60 * s, 60 * s); // room for stickers
	if (id == "fondu") {
		st.opacity = easeInOut(a);
	} else if (id == "bas") {
		p.translate(0, (1 - eo) * 90 * s);
		st.opacity = eo;
	} else if (id == "gauche") {
		p.translate(-(1 - eo) * (box.right() + 40 * s), 0);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "droite") {
		p.translate((1 - eo) * (canvas.width() - box.left() + 40 * s), 0);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "chute") {
		p.translate(0, -(1 - bounceOut(a)) * 220 * s);
		st.opacity = std::min(1.0, a * 4);
	} else if (id == "zoom") {
		const double k = 0.55 + 0.45 * backOut(a);
		scaleAround(p, c, k, k);
		st.opacity = eo;
	} else if (id == "recul") {
		const double k = 1.4 - 0.4 * eo;
		scaleAround(p, c, k, k);
		st.opacity = eo;
	} else if (id == "rebond") {
		const double k = elasticOut(a);
		scaleAround(p, c, k, k);
		st.opacity = std::min(1.0, a * 5);
	} else if (id == "rideau") {
		const double w = wide.width() * easeInOut(a);
		p.setClipRect(QRectF(c.x() - w / 2, wide.top(), w, wide.height()), Qt::IntersectClip);
	} else if (id == "volet_bas") {
		const double h = wide.height() * easeInOut(a);
		p.setClipRect(QRectF(wide.left(), wide.bottom() - h, wide.width(), h), Qt::IntersectClip);
		p.translate(0, (1 - eo) * 30 * s);
	} else if (id == "balayage") {
		p.setClipRect(QRectF(wide.left(), wide.top(), wide.width() * easeInOut(a), wide.height()), Qt::IntersectClip);
	} else if (id == "balayage_inverse") {
		const double w = wide.width() * easeInOut(a);
		p.setClipRect(QRectF(wide.right() - w, wide.top(), w, wide.height()), Qt::IntersectClip);
	} else if (id == "diagonale") {
		const double k = easeInOut(a) * (wide.width() + wide.height());
		QPainterPath path;
		path.moveTo(wide.left() - wide.height(), wide.bottom());
		path.lineTo(wide.left() - wide.height() + k, wide.bottom());
		path.lineTo(wide.left() + k, wide.top());
		path.lineTo(wide.left() - wide.height() * 2, wide.top());
		path.closeSubpath();
		p.setClipPath(path, Qt::IntersectClip);
	} else if (id == "iris") {
		const double r = std::hypot(wide.width(), wide.height()) / 2 * easeInOut(a);
		QPainterPath path;
		path.addEllipse(c, r, r);
		p.setClipPath(path, Qt::IntersectClip);
	} else if (id == "bascule") {
		QTransform t;
		t.translate(c.x(), box.bottom());
		t.rotate((1 - eo) * 85, Qt::XAxis);
		t.translate(-c.x(), -box.bottom());
		p.setTransform(t, true);
		st.opacity = std::min(1.0, a * 2);
	} else if (id == "rotation") {
		p.translate(box.left(), box.bottom());
		p.rotate(-(1 - eo) * 9);
		p.translate(-box.left(), -box.bottom());
		p.translate(0, (1 - eo) * 40 * s);
		st.opacity = eo;
	} else if (id == "machine") {
		st.opacity = std::min(1.0, a * 6);
		st.reveal.chars = clamp01((a - 0.12) / 0.88);
	} else if (id == "mots") {
		st.opacity = std::min(1.0, a * 6);
		st.reveal.chars = clamp01((a - 0.12) / 0.88);
		st.reveal.words = true;
	} else if (id == "lignes") {
		st.opacity = std::min(1.0, a * 5);
		st.reveal.lines = clamp01((a - 0.15) / 0.85);
	} else if (id == "eclat") {
		st.opacity = eo;
		st.flash = std::pow(1 - a, 1.5) * 0.9 * std::min(1.0, a * 6);
		const double k = 1.04 - 0.04 * eo;
		scaleAround(p, c, k, k);
	} else if (id == "ruban") {
		st.sweep = a;
		st.opacity = a < 0.5 ? 0 : 1;
	} else if (id == "etirement") {
		scaleAround(p, c, backOut(a), 1);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "depliage") {
		scaleAround(p, QPointF(c.x(), box.top()), 1, eo);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "elastique") {
		p.translate(-(1 - elasticOut(a)) * 420 * s, 0);
		st.opacity = std::min(1.0, a * 4);
	} else if (id == "traine") {
		const double d = (1 - eo) * (box.right() + 40 * s);
		p.translate(-d, 0);
		st.ghost = std::min(d, 160 * s) * (1 - a);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "sticker") {
		const double k = 0.4 + 0.6 * backOut(a);
		p.translate(c);
		p.rotate(-(1 - backOut(a)) * 14);
		p.scale(k, k);
		p.translate(-c);
		st.opacity = std::min(1.0, a * 3);
	} else if (id == "volet_bleu") {
		st.panel = a;
		st.opacity = a < 0.5 ? 0 : 1;
	} else if (id == "reference") {
		st.opacity = clamp01(a * 2.2);
		p.translate(0, (1 - easeOut(clamp01(a * 2))) * 40 * s);
		st.reveal.opacity = clamp01((a - 0.5) * 2);
	} else if (id == "respiration") {
		const double k = 0.9 + 0.1 * eo + 0.05 * std::sin(kPi * clamp01(a));
		scaleAround(p, c, k, k);
		st.opacity = eo;
	} else if (id == "ascension") {
		p.translate(0, (1 - easeInOut(a)) * 160 * s);
		st.opacity = easeInOut(a);
	} else { // the classic slide
		p.translate(0, (1 - eo) * 50 * s);
		st.opacity = eo;
	}
	return st;
}

void drawAnimOverlay(QPainter &p, const AnimState &st, const QRectF &box, double s)
{
	const QRectF r = box.adjusted(-8 * s, -8 * s, 8 * s, 8 * s);
	if (st.flash > 0) {
		p.save();
		p.setOpacity(st.flash);
		p.setPen(Qt::NoPen);
		p.setBrush(Qt::white);
		p.drawRoundedRect(r, 30 * s, 30 * s);
		p.restore();
	}
	if (st.sweep >= 0 && st.sweep < 1) {
		// A blue ribbon grows from the left over the graphic, then leaves to the right.
		const double a = st.sweep;
		const double l = a < 0.5 ? r.left() : r.left() + r.width() * easeInOut((a - 0.5) * 2);
		const double rr = a < 0.5 ? r.left() + r.width() * easeInOut(a * 2) : r.right();
		p.save();
		p.setPen(Qt::NoPen);
		p.setBrush(kBlue);
		p.setOpacity(1);
		p.drawRoundedRect(QRectF(l, r.top(), std::max(0.0, rr - l), r.height()), 22 * s, 22 * s);
		p.restore();
	}
	if (st.panel >= 0 && st.panel < 1) {
		const double a = st.panel;
		const double top = a < 0.5 ? r.bottom() - r.height() * easeInOut(a * 2) : r.top();
		const double bottom = a < 0.5 ? r.bottom() : r.bottom() - r.height() * easeInOut((a - 0.5) * 2);
		p.save();
		p.setPen(Qt::NoPen);
		p.setBrush(kBlue);
		p.setOpacity(1);
		p.drawRect(QRectF(r.left(), top, r.width(), std::max(0.0, bottom - top)));
		p.restore();
	}
}


// ---------------------------------------------------------------- verse, bottom

namespace {

struct VerseLook {
	const char *id;
	const char *label;
	int shape;
	QColor card, accent, text, ref;
	double alpha;
};

const QVector<VerseLook> &verseLookList()
{
	static const QColor W = Qt::white;
	static const QVector<VerseLook> list = {
		{"", "Carte nuit", 0, kNightLight, kBlue, W, kSky, 0.95},
		{"carte_bleue", "Carte bleue", 0, kBlue, W, W, kNight, 1},
		{"carte_blanche", "Carte blanche", 0, W, kBlue, kNight, kBlue, 1},
		{"pilule_nuit", "Pilule nuit", 1, kNight, kBlue, W, W, 0.92},
		{"pilule_bleue", "Pilule bleue", 1, kBlue, kNight, W, W, 1},
		{"bande_bleue", "Bande bleue pleine largeur", 2, kBlue, kNight, W, kSky, 1},
		{"bande_nuit", "Bande nuit et rouge", 2, kNight, kRed, W, W, 0.95},
		{"ruban_bleu", "Ruban incliné bleu", 3, kNightLight, kBlue, W, W, 0.96},
		{"ruban_rouge", "Ruban incliné rouge", 3, kNightLight, kRed, W, W, 0.96},
		{"minimal", "Minimal, sans fond", 4, Qt::transparent, kBlue, W, kSky, 1},
		{"minimal_rouge", "Minimal rouge", 4, Qt::transparent, kRed, W, W, 1},
		{"guillemets_nuit", "Guillemets nuit", 5, kNightLight, kBlue, W, kSky, 0.95},
		{"guillemets_blanc", "Guillemets blanc", 5, W, kBlue, kNight, kBlue, 1},
		{"reference_bleue", "Référence à gauche, bleue", 6, kNightLight, kBlue, W, W, 0.95},
		{"reference_rouge", "Référence à gauche, rouge", 6, kNightLight, kRed, W, W, 0.95},
		{"sticker_blanc", "Sticker blanc", 7, W, kRed, kNight, W, 1},
		{"encadre_bleu", "Encadré bleu", 8, kNight, kBlue, W, kSky, 0.6},
		{"deux_tons", "Deux tons", 9, kNightLight, kBlue, W, W, 0.96},
		{"centre_nuit", "Centré nuit", 10, kNightLight, kBlue, W, kSky, 0.95},
		{"centre_bleu", "Centré bleu", 10, kBlue, W, W, kNight, 1},
	};
	return list;
}

const VerseLook &verseLook(const QString &id)
{
	for (const VerseLook &l : verseLookList())
		if (id == l.id)
			return l;
	return verseLookList().first();
}

QColor withAlpha(QColor c, double a)
{
	c.setAlphaF(c.alphaF() * a);
	return c;
}

} // namespace

QVector<Choice> verseLooks()
{
	QVector<Choice> out = verseDesigns();
	for (const VerseLook &l : verseLookList())
		out.append({l.id, T(l.label)});
	return out;
}

QRectF paintVerseLower(QPainter *p, const QString &lookId, const Graphic &g, double W, double bottom, double s,
		       const Reveal &rv)
{
	if (isVerseDesign(lookId))
		return paintVerseDesign(p, lookId, g, W, bottom, s, rv);
	VerseLook L = verseLook(lookId); // with the team's colours
	L.card = pick(Role::Fill, L.card);
	L.accent = pick(Role::Accent, L.accent);
	L.text = pick(Role::Text, L.text);
	L.ref = pick(Role::Ref, L.ref);
	const double cw = std::min(1560 * s, W - 160 * s);
	const double x0 = (W - cw) / 2;
	const QString ref = g.title.toUpper();
	const QFont refF = font("Sora", 26 * s, QFont::DemiBold, 3 * s);
	const double refLine = QFontMetricsF(refF).height();
	const double refH = ref.isEmpty() ? 0 : refLine + 12 * s;
	auto fill = [&](const QRectF &r, double radius, const QColor &c) {
		p->setPen(Qt::NoPen);
		p->setBrush(c);
		p->drawRoundedRect(r, radius, radius);
	};
	// The card itself follows the team's choice: colour, gradient, image or none.
	auto cardFill = [&](const QRectF &r, double radius) {
		QPainterPath path;
		path.addRoundedRect(r, radius, radius);
		fillShape(*p, path, withAlpha(L.card, L.alpha));
	};
	switch (L.shape) {
	case 1: { // pill: reference chip, then the text
		const QFont chipF = font("Sora", 24 * s, QFont::Bold, 2 * s);
		const double chipW = ref.isEmpty() ? 0 : QFontMetricsF(chipF).horizontalAdvance(ref) + 48 * s;
		const double pad = 34 * s;
		const double tw = cw - chipW - 3 * pad;
		const QFont tf = fitFont(g.text, "DM Sans", QFont::Medium, 36 * s, 22 * s, QSizeF(tw, 124 * s));
		const double th = wrapHeight(g.text, tf, tw);
		const double h = std::max(th + 2 * 28 * s, 92 * s);
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		cardFill(box, std::min(h / 2, 56 * s));
		if (chipW > 0) {
			const QRectF chip(box.left() + 20 * s, box.center().y() - 26 * s, chipW, 52 * s);
			fill(chip, 26 * s, L.accent);
			p->setPen(L.ref);
			p->setFont(chipF);
			p->drawText(chip, Qt::AlignCenter, ref);
		}
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(box.left() + 20 * s + chipW + pad, box.center().y() - th / 2, tw, th),
			    false, rv);
		return box;
	}
	case 2: { // band across the whole picture, reference block on the left
		const double blockW = 340 * s, pad = 48 * s;
		const double tw = W - blockW - 2 * pad - 60 * s;
		const QFont tf = fitFont(g.text, "Sora", QFont::Light, 40 * s, 24 * s, QSizeF(tw, 150 * s));
		const double th = wrapHeight(g.text, tf, tw);
		const double h = std::max(th + 2 * 34 * s, 150 * s);
		const QRectF box(0, bottom - h, W, h);
		if (!p)
			return box;
		cardFill(box, 0);
		QPainterPath block;
		block.moveTo(box.left(), box.top());
		block.lineTo(box.left() + blockW + 40 * s, box.top());
		block.lineTo(box.left() + blockW, box.bottom());
		block.lineTo(box.left(), box.bottom());
		block.closeSubpath();
		p->setBrush(L.accent);
		p->drawPath(block);
		p->setPen(L.ref == kSky && L.accent == kNight ? kSky : Qt::white);
		const QFont bf = font("Sora", 30 * s, QFont::Bold, 2 * s);
		p->setFont(bf);
		p->drawText(QRectF(box.left() + 40 * s, box.top(), blockW - 60 * s, h), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, ref);
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(blockW + pad + 40 * s, box.center().y() - th / 2, tw, th), false, rv);
		return box;
	}
	case 4: { // minimal: the words alone, with a shadow
		const QFont tf = fitFont(g.text, "Sora", QFont::DemiBold, 46 * s, 26 * s, QSizeF(cw, 180 * s));
		const double th = wrapHeight(g.text, tf, cw);
		const double h = refH + 14 * s + th;
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		{ // a soft dark veil from the bottom, so the words read on any picture
			const QRectF veil(0, box.top() - 170 * s, W, box.height() + 170 * s + 400 * s);
			QLinearGradient grad(veil.topLeft(), QPointF(veil.left(), box.bottom() + 40 * s));
			grad.setColorAt(0, withAlpha(kNight, 0));
			grad.setColorAt(0.55, withAlpha(kNight, 0.55));
			grad.setColorAt(1, withAlpha(kNight, 0.85));
			p->setPen(Qt::NoPen);
			p->setBrush(grad);
			p->drawRect(veil);
		}
		fill(QRectF(box.left(), box.top() + refLine / 2 - 3 * s, 64 * s, 6 * s), 3 * s, L.accent);
		p->setPen(L.ref);
		p->setFont(refF);
		p->drawText(QRectF(box.left() + 84 * s, box.top(), cw, refLine), Qt::AlignLeft | Qt::AlignVCenter, ref);
		const QRectF tr(box.left(), box.top() + refH + 14 * s, cw, th);
		p->setPen(QColor(0, 0, 0, 190));
		drawWrapped(*p, g.text, tf, tr.translated(2.5 * s, 3.5 * s), false, rv);
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, tr, false, rv);
		return box;
	}
	case 6: { // reference block on the left, text card on the right
		const double blockW = 330 * s, pad = 44 * s;
		const double tw = cw - blockW - 2 * pad;
		const QFont tf = fitFont(g.text, "Sora", QFont::Light, 40 * s, 22 * s, QSizeF(tw, 160 * s));
		const double th = wrapHeight(g.text, tf, tw);
		const double h = std::max(th + 2 * 38 * s, 150 * s);
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		cardFill(box, 28 * s);
		p->save();
		p->setClipRect(QRectF(box.left(), box.top(), blockW, h), Qt::IntersectClip);
		fill(box, 28 * s, L.accent);
		p->restore();
		p->setPen(L.ref);
		p->setFont(font("Sora", 32 * s, QFont::Bold, 2 * s));
		p->drawText(QRectF(box.left() + 30 * s, box.top() + 20 * s, blockW - 60 * s, h - 40 * s - (g.tag.isEmpty() ? 0 : 30 * s)),
			    Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, ref);
		if (!g.tag.isEmpty()) {
			p->setFont(font("DM Sans", 18 * s, QFont::Bold, 2 * s));
			p->setPen(withAlpha(Qt::white, 0.8));
			p->drawText(QRectF(box.left() + 30 * s, box.bottom() - 52 * s, blockW - 60 * s, 30 * s),
				    Qt::AlignLeft | Qt::AlignVCenter, g.tag.toUpper());
		}
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(box.left() + blockW + pad, box.center().y() - th / 2, tw, th), false, rv);
		return box;
	}
	case 9: { // two tones: a coloured strip with the reference above the text
		const double strip = 58 * s, padX = 52 * s;
		const QFont tf = fitFont(g.text, "Sora", QFont::Light, 40 * s, 22 * s, QSizeF(cw - 2 * padX, 160 * s));
		const double th = wrapHeight(g.text, tf, cw - 2 * padX);
		const double h = strip + th + 2 * 30 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		cardFill(box, 26 * s);
		p->save();
		p->setClipRect(QRectF(box.left(), box.top(), cw, strip), Qt::IntersectClip);
		fill(box, 26 * s, L.accent);
		p->restore();
		p->setPen(L.ref);
		p->setFont(font("Sora", 24 * s, QFont::Bold, 3 * s));
		p->drawText(QRectF(box.left() + padX, box.top(), cw - 2 * padX, strip), Qt::AlignLeft | Qt::AlignVCenter, ref);
		p->setFont(font("DM Sans", 18 * s, QFont::Bold, 2 * s));
		p->drawText(QRectF(box.left() + padX, box.top(), cw - 2 * padX, strip), Qt::AlignRight | Qt::AlignVCenter,
			    g.tag.toUpper());
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(box.left() + padX, box.top() + strip + 30 * s, cw - 2 * padX, th), false, rv);
		return box;
	}
	case 10: { // centred, the reference under the words
		const double padX = 80 * s;
		const QFont tf = fitFont(g.text, "Sora", QFont::Light, 42 * s, 24 * s, QSizeF(cw - 2 * padX, 170 * s));
		const double th = wrapHeight(g.text, tf, cw - 2 * padX);
		const double h = 40 * s + th + 22 * s + refH + 30 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		cardFill(box, 34 * s);
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(box.left() + padX, box.top() + 40 * s, cw - 2 * padX, th), true, rv);
		const double y = box.top() + 40 * s + th + 22 * s;
		fill(QRectF(box.center().x() - 30 * s, y - 6 * s, 60 * s, 4 * s), 2 * s, L.accent);
		p->setPen(L.ref);
		p->setFont(refF);
		p->drawText(QRectF(box.left(), y, cw, refLine + 8 * s), Qt::AlignHCenter | Qt::AlignVCenter, ref);
		sticker(*p, QPointF(box.right() - 150 * s, box.top() - 2 * s), g.tag, L.accent == Qt::white ? kNight : L.accent,
			Qt::white, s, -4);
		return box;
	}
	default: { // cards: 0 classic, 3 tilted ribbon, 5 quote marks, 7 sticker, 8 frame
		const bool quote = L.shape == 5;
		const double padX = 64 * s, indent = quote ? 96 * s : 0;
		const double tw = cw - 2 * padX - indent;
		const QFont tf = fitFont(g.text, "Sora", QFont::Light, 42 * s, 24 * s, QSizeF(tw, 168 * s));
		const double th = wrapHeight(g.text, tf, tw);
		const bool refAbove = L.shape == 0 || L.shape == 8;
		const double h = quote ? 44 * s + th + 18 * s + refH + 30 * s
				 : (L.shape == 3 || L.shape == 7) ? 56 * s + th + 44 * s
								  : 44 * s + refH + th + 42 * s;
		const QRectF box(x0, bottom - h, cw, h);
		if (!p)
			return box;
		p->save();
		if (L.shape == 3 || L.shape == 7) { // slightly tilted, like a sticker on the picture
			p->translate(box.center());
			p->rotate(L.shape == 3 ? -1.4 : -0.9);
			p->translate(-box.center());
		}
		if (L.shape == 8) {
			cardFill(box, 26 * s);
			p->setPen(QPen(L.accent, 3.5 * s));
			p->setBrush(Qt::NoBrush);
			p->drawRoundedRect(box.adjusted(1.75 * s, 1.75 * s, -1.75 * s, -1.75 * s), 25 * s, 25 * s);
		} else {
			cardFill(box, 30 * s);
		}
		if (L.shape == 0)
			fill(QRectF(box.left() + 28 * s, box.top() + 38 * s, 9 * s, h - 76 * s), 4.5 * s, L.accent);
		if (quote) {
			p->setPen(L.accent);
			p->setFont(font("Sora", 190 * s, QFont::Bold));
			p->drawText(QRectF(box.left() + 30 * s, box.top() - 34 * s, 140 * s, 220 * s), Qt::AlignLeft | Qt::AlignTop,
				    QStringLiteral("“"));
		}
		double ty = box.top() + 44 * s;
		if (refAbove && !ref.isEmpty()) {
			p->setPen(L.ref);
			p->setFont(refF);
			p->drawText(QRectF(box.left() + padX, box.top() + 44 * s, tw, refH), Qt::AlignLeft | Qt::AlignTop, ref);
			ty += refH;
		}
		if (L.shape == 3 || L.shape == 7)
			ty = box.top() + 56 * s;
		p->setPen(L.text);
		drawWrapped(*p, g.text, tf, QRectF(box.left() + padX + indent, ty, tw, th), false, rv);
		if (quote && !ref.isEmpty()) {
			p->setPen(L.ref);
			p->setFont(refF);
			p->drawText(QRectF(box.left() + padX, ty + th + 18 * s, cw - 2 * padX, refH), Qt::AlignRight | Qt::AlignTop,
				    QStringLiteral("—  ") + ref);
		}
		p->restore();
		if (L.shape == 3 || L.shape == 7) // the reference is the sticker
			sticker(*p, QPointF(box.left() + 120 * s + ref.size() * 6 * s, box.top() - 4 * s), g.title, L.accent,
				L.ref, s * 1.25, L.shape == 3 ? -4 : -7);
		else
			sticker(*p, QPointF(box.right() - 150 * s, box.top() - 2 * s), g.tag, L.accent == Qt::white ? kNight : L.accent,
				Qt::white, s, -4);
		if ((L.shape == 3 || L.shape == 7) && !g.tag.isEmpty())
			sticker(*p, QPointF(box.right() - 140 * s, box.bottom() + 2 * s), g.tag, L.shape == 7 ? kNight : kSky,
				L.shape == 7 ? Qt::white : kNight, s, 3);
		return box;
	}
	}
}


// ---------------------------------------------------------------- name bars

QVector<Choice> nameStyles()
{
	return {{"", T("Pilule bleue")},
		{"carte", T("Carte nuit à barre bleue")},
		{"bande", T("Bande bleue coupée")},
		{"centre", T("Centré")},
		{"souligne", T("Souligné, sans fond")}};
}

QRectF paintName(QPainter *p, const QString &style, const Graphic &g, double W, double H, double s, double inset,
		 const QPixmap &ribbon)
{
	// The team's colours (Personnaliser) replace the charter's, colour by colour.
	using hdraw::Role;
	const QColor kNight = hdraw::pick(Role::Fill, hdraw::kNight);
	const QColor kNightLight = hdraw::pick(Role::Fill2, hdraw::kNightLight);
	const QColor kBlue = hdraw::pick(Role::Accent, hdraw::kBlue);
	const QColor kRed = hdraw::pick(Role::Accent2, hdraw::kRed);
	const QColor kSky = hdraw::pick(Role::Light, hdraw::kSky);
	const QColor kTextW = hdraw::pick(Role::Text, QColor(Qt::white));
	const QString name = g.title.isEmpty() ? QString("Nom") : g.title;
	const double base = H - 140 * s - inset; // bottom of the graphic
	if (style == "carte") {
		const QFont nf = font("Sora", 44 * s, QFont::Bold), rf = font("DM Sans", 26 * s, QFont::Medium);
		const double nw = QFontMetricsF(nf).horizontalAdvance(name);
		const double rw = g.text.isEmpty() ? 0 : QFontMetricsF(rf).horizontalAdvance(g.text);
		const double w = std::max(nw, rw) + 2 * 40 * s + 14 * s;
		const double h = 30 * s + QFontMetricsF(nf).height() + (g.text.isEmpty() ? 0 : QFontMetricsF(rf).height() + 4 * s) + 28 * s;
		const QRectF box(96 * s, base - h, w, h);
		if (!p)
			return box;
		p->setPen(Qt::NoPen);
		p->setBrush(withAlpha(kNight, 0.94));
		p->drawRoundedRect(box, 22 * s, 22 * s);
		p->setBrush(kBlue);
		p->drawRoundedRect(QRectF(box.left() + 22 * s, box.top() + 26 * s, 8 * s, h - 52 * s), 4 * s, 4 * s);
		p->setPen(kTextW);
		p->setFont(nf);
		p->drawText(QRectF(box.left() + 54 * s, box.top() + 26 * s, w, QFontMetricsF(nf).height()), Qt::AlignLeft | Qt::AlignVCenter, name);
		p->setPen(kSky);
		p->setFont(rf);
		p->drawText(QRectF(box.left() + 54 * s, box.top() + 30 * s + QFontMetricsF(nf).height(), w, QFontMetricsF(rf).height()),
			    Qt::AlignLeft | Qt::AlignVCenter, g.text);
		sticker(*p, QPointF(box.right() - 30 * s, box.top() - 4 * s), g.tag, kRed, kTextW, s, -5);
		return box;
	}
	if (style == "bande") {
		const QFont nf = font("Sora", 44 * s, QFont::Bold), rf = font("DM Sans", 26 * s, QFont::Medium);
		const double nw = std::max(QFontMetricsF(nf).horizontalAdvance(name),
					   g.text.isEmpty() ? 0.0 : QFontMetricsF(rf).horizontalAdvance(g.text));
		const double h = g.text.isEmpty() ? 96 * s : 124 * s;
		const double w = 96 * s + nw + 120 * s;
		const QRectF box(0, base - h, w, h);
		if (!p)
			return box;
		QPainterPath path;
		path.moveTo(0, box.top());
		path.lineTo(w, box.top());
		path.lineTo(w - 50 * s, box.bottom());
		path.lineTo(0, box.bottom());
		path.closeSubpath();
		p->setPen(Qt::NoPen);
		p->setBrush(kBlue);
		p->drawPath(path);
		p->setBrush(kRed);
		p->drawRect(QRectF(0, box.top(), 18 * s, h));
		p->setPen(kTextW);
		p->setFont(nf);
		const double nh = QFontMetricsF(nf).height();
		const double top = box.top() + (h - nh - (g.text.isEmpty() ? 0 : QFontMetricsF(rf).height())) / 2;
		p->drawText(QRectF(70 * s, top, nw + 20 * s, nh), Qt::AlignLeft | Qt::AlignVCenter, name);
		p->setPen(withAlpha(kTextW, 0.85));
		p->setFont(rf);
		p->drawText(QRectF(70 * s, top + nh, nw + 20 * s, QFontMetricsF(rf).height()), Qt::AlignLeft | Qt::AlignVCenter, g.text);
		sticker(*p, QPointF(w - 40 * s, box.top() - 4 * s), g.tag, kTextW, kBlue, s, -5);
		return box;
	}
	if (style == "centre") {
		const QFont nf = font("Sora", 44 * s, QFont::Bold), rf = font("DM Sans", 26 * s, QFont::Medium);
		const double nw = QFontMetricsF(nf).horizontalAdvance(name);
		const double pillH = 84 * s, pw = nw + 90 * s;
		const double roleH = g.text.isEmpty() ? 0 : 48 * s;
		const double rw = g.text.isEmpty() ? 0 : QFontMetricsF(rf).horizontalAdvance(g.text) + 56 * s;
		const QRectF pill((W - pw) / 2, base - roleH - pillH, pw, pillH);
		const QRectF box = pill.united(QRectF((W - rw) / 2, pill.bottom(), rw, roleH));
		if (!p)
			return box;
		p->setPen(Qt::NoPen);
		if (!g.text.isEmpty()) {
			const QRectF role((W - rw) / 2, pill.bottom() - 10 * s, rw, roleH + 10 * s);
			p->setBrush(kNightLight);
			p->drawRoundedRect(role, 22 * s, 22 * s);
			p->setPen(kSky);
			p->setFont(rf);
			p->drawText(role.adjusted(0, 10 * s, 0, 0), Qt::AlignCenter, g.text);
			p->setPen(Qt::NoPen);
		}
		p->setBrush(kBlue);
		p->drawRoundedRect(pill, pillH / 2, pillH / 2);
		p->setPen(kTextW);
		p->setFont(nf);
		p->drawText(pill, Qt::AlignCenter, name);
		sticker(*p, QPointF(pill.right() - 20 * s, pill.top() - 4 * s), g.tag, kSky, kNight, s, -5);
		return box;
	}
	if (style == "souligne") {
		const QFont nf = font("Sora", 54 * s, QFont::Bold), rf = font("DM Sans", 28 * s, QFont::Medium);
		const double nw = QFontMetricsF(nf).horizontalAdvance(name), nh = QFontMetricsF(nf).height();
		const double rh = g.text.isEmpty() ? 0 : QFontMetricsF(rf).height();
		const double h = nh + 18 * s + 8 * s + 12 * s + rh;
		const QRectF box(96 * s, base - h, std::max(nw, 300 * s), h);
		if (!p)
			return box;
		{ // a soft dark veil from the bottom left, so the words read on any picture
			const QRectF veil(0, box.top() - 120 * s, box.right() + 520 * s, H - box.top() + 120 * s);
			QRadialGradient grad(QPointF(box.left(), box.bottom()), veil.width() * 0.75);
			grad.setColorAt(0, withAlpha(kNight, 0.78));
			grad.setColorAt(0.6, withAlpha(kNight, 0.45));
			grad.setColorAt(1, withAlpha(kNight, 0));
			p->setPen(Qt::NoPen);
			p->setBrush(grad);
			p->drawRect(veil);
		}
		p->setFont(nf);
		p->setPen(QColor(0, 0, 0, 170));
		p->drawText(QRectF(box.left() + 3 * s, box.top() + 4 * s, nw + 10 * s, nh), Qt::AlignLeft | Qt::AlignVCenter, name);
		p->setPen(kTextW);
		p->drawText(QRectF(box.left(), box.top(), nw + 10 * s, nh), Qt::AlignLeft | Qt::AlignVCenter, name);
		p->setPen(Qt::NoPen);
		p->setBrush(kBlue);
		p->drawRoundedRect(QRectF(box.left(), box.top() + nh + 10 * s, std::min(nw, 220 * s), 8 * s), 4 * s, 4 * s);
		p->setBrush(kRed);
		p->drawEllipse(QPointF(box.left() + std::min(nw, 220 * s) + 18 * s, box.top() + nh + 14 * s), 5 * s, 5 * s);
		p->setFont(rf);
		p->setPen(QColor(0, 0, 0, 160));
		p->drawText(QRectF(box.left() + 2 * s, box.top() + nh + 32 * s, 1200 * s, rh), Qt::AlignLeft | Qt::AlignVCenter, g.text);
		p->setPen(QColor("#DCE6FF"));
		p->drawText(QRectF(box.left(), box.top() + nh + 30 * s, 1200 * s, rh), Qt::AlignLeft | Qt::AlignVCenter, g.text);
		return box;
	}
	// Classic: blue pill with the ribbon, role tab underneath.
	const QFont nameF = font("Sora", 46 * s, QFont::Bold);
	const QFont roleF = font("DM Sans", 28 * s, QFont::Medium);
	const double nw = QFontMetricsF(nameF).horizontalAdvance(name);
	const double pillH = 88 * s, icon = 66 * s, pad = 11 * s;
	const double x0 = 96 * s;
	const double roleH = g.text.isEmpty() ? 0 : 52 * s;
	const double pillY = base - roleH - pillH;
	const QRectF pill(x0, pillY, pad + icon + 22 * s + nw + 40 * s, pillH);
	const double rw = g.text.isEmpty() ? 0 : QFontMetricsF(roleF).horizontalAdvance(g.text) + 52 * s;
	const QRectF role(x0 + 44 * s, pill.bottom() - 8 * s, rw, roleH + 8 * s);
	const QRectF box = g.text.isEmpty() ? pill : pill.united(role);
	if (!p)
		return box;
	if (!g.text.isEmpty()) {
		p->setPen(Qt::NoPen);
		p->setBrush(kNightLight);
		p->drawRoundedRect(role, 22 * s, 22 * s);
		p->setPen(kSky);
		p->setFont(roleF);
		p->drawText(role.adjusted(26 * s, 8 * s, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, g.text);
	}
	p->setPen(Qt::NoPen);
	p->setBrush(kBlue);
	p->drawRoundedRect(pill, pillH / 2, pillH / 2);
	const QRectF circle(pill.left() + pad, pill.top() + pad, icon, icon);
	p->setBrush(kTextW);
	p->drawEllipse(circle);
	if (!ribbon.isNull())
		p->drawPixmap(circle.adjusted(12 * s, 12 * s, -12 * s, -12 * s).toRect(), ribbon);
	p->setPen(kTextW);
	p->setFont(nameF);
	p->drawText(QRectF(circle.right() + 22 * s, pill.top(), nw + 10 * s, pillH), Qt::AlignLeft | Qt::AlignVCenter, name);
	sticker(*p, QPointF(pill.right() - 36 * s, pill.top() - 4 * s), g.tag, kSky, kNight, s, -5);
	return box;
}

// ---------------------------------------------------------------- logos

QVector<Choice> logoStyles()
{
	return {{"", T("En haut à droite")},
		{"hg", T("En haut à gauche")},
		{"bd", T("En bas à droite")},
		{"bg", T("En bas à gauche")},
		{"pastille", T("Sur une pastille blanche")},
		{"nuit", T("Sur une pastille nuit")},
		{"icone", T("Ruban seul, discret")},
		{"rond", T("Ruban dans un rond blanc")},
		{"filigrane", T("Filigrane au centre")},
		{"grand", T("Grand au centre (ouverture)")}};
}

void paintLogo(QPainter &p, const QString &style, const QPixmap &logo, const QPixmap &ribbon, double W, double H,
	       double s, double e, double inset, double t)
{
	Q_UNUSED(t);
	const QPixmap &img = (style == "icone" || style == "rond") && !ribbon.isNull() ? ribbon : logo;
	if (img.isNull())
		return;
	const double ar = double(img.width()) / std::max(1, img.height());
	const double m = 52 * s;
	if (style == "filigrane") {
		const double w = W * 0.42, h = w / ar;
		p.setOpacity(e * 0.1);
		p.drawPixmap(QRectF((W - w) / 2, (H - h) / 2, w, h), img, QRectF(img.rect()));
		return;
	}
	if (style == "grand") {
		const double h = 230 * s, w = h * ar;
		const QPointF c(W / 2, H / 2);
		p.translate(c);
		p.scale(0.82 + 0.18 * e, 0.82 + 0.18 * e);
		p.translate(-c);
		p.setOpacity(e);
		p.drawPixmap(QRectF((W - w) / 2, (H - h) / 2, w, h), img, QRectF(img.rect()));
		return;
	}
	const double lh = style == "icone" ? 64 * s : style == "rond" ? 54 * s : 76 * s;
	const double lw = lh * ar;
	const bool left = style == "hg" || style == "bg";
	const bool bottom = style == "bd" || style == "bg";
	const double padX = (style == "pastille" || style == "nuit") ? 22 * s : style == "rond" ? 21 * s : 0;
	const double padY = (style == "pastille" || style == "nuit") ? 14 * s : style == "rond" ? 21 * s : 0;
	const double bw = lw + 2 * padX, bh = lh + 2 * padY;
	const double x = left ? m : W - m - bw;
	const double y = bottom ? H - 48 * s - bh - inset : 48 * s;
	const QRectF back(x, y, bw, bh);
	p.setOpacity(e * 0.97);
	if (padX > 0) {
		p.setPen(Qt::NoPen);
		p.setBrush(style == "nuit" ? withAlpha(kNight, 0.85) : QColor(Qt::white));
		if (style == "rond")
			p.drawEllipse(back);
		else
			p.drawRoundedRect(back, bh / 2, bh / 2);
	}
	p.drawPixmap(QRectF(x + padX, y + padY, lw, lh), img, QRectF(img.rect()));
}

// ---------------------------------------------------------------- tickers

namespace {
struct TickerLook {
	const char *id, *label;
	QColor band, text, chipBg, chipFg;
	int chip; // 0 pill, 1 block, 2 none, 3 tilted sticker
	bool top;
	double h;
	const char *sep;
	double speed;
};
const QVector<TickerLook> &tickerList()
{
	static const QColor W = Qt::white;
	static const QVector<TickerLook> list = {
		{"", "Bleu", kBlue, W, kNight, W, 0, false, 64, "•", 130},
		{"nuit", "Nuit, étiquette bleue", kNight, W, kBlue, W, 1, false, 64, "•", 130},
		{"rouge", "Rouge", kRed, W, kNight, W, 0, false, 64, "•", 130},
		{"blanc", "Blanc, étiquette bleue", W, kNight, kBlue, W, 1, false, 64, "•", 120},
		{"ciel", "Bleu ciel", kSky, kNight, kNight, W, 0, false, 64, "✦", 120},
		{"haut_bleu", "Bleu, en haut", kBlue, W, kNight, W, 0, true, 58, "•", 120},
		{"sticker_nuit", "Nuit, sticker rouge", kNight, W, kRed, W, 3, false, 68, "✦", 130},
		{"fin", "Fin, sans étiquette", kBlue, W, kBlue, W, 2, false, 46, "✦", 110},
		{"rouge_bloc", "Rouge, étiquette nuit", kRed, W, kNight, W, 1, false, 64, "•", 130},
		{"haut_nuit", "Nuit fin, en haut", kNight, W, kBlue, W, 0, true, 48, "•", 110},
		{"blanc_sticker", "Blanc, sticker rouge", W, kNight, kRed, W, 3, false, 68, "•", 120},
		{"epais", "Épais bleu", kBlue, W, kNight, W, 0, false, 84, "•", 140},
		{"nuit_rouge", "Nuit, étiquette rouge", kNight, W, kRed, W, 0, false, 64, "•", 130},
		{"ciel_bloc", "Bleu ciel, étiquette nuit", kSky, kNight, kNight, W, 1, false, 64, "•", 120},
		{"haut_rouge", "Rouge, en haut", kRed, W, W, kRed, 0, true, 58, "•", 120},
	};
	return list;
}
const TickerLook &tickerLook(const QString &id)
{
	for (const TickerLook &l : tickerList())
		if (id == l.id)
			return l;
	return tickerList().first();
}
} // namespace

QVector<Choice> tickerStyles()
{
	QVector<Choice> out;
	for (const TickerLook &l : tickerList())
		out.append({l.id, T(l.label)});
	return out;
}

bool tickerOnTop(const QString &style) { return tickerLook(style).top; }
double tickerHeight(const QString &style, double s) { return tickerLook(style).h * s; }

void paintTicker(QPainter &p, const QString &style, const Graphic &g, double W, double H, double s, double e, double t)
{
	TickerLook L = tickerLook(style);
	L.band = hdraw::pick(hdraw::Role::Fill, L.band);
	L.text = hdraw::pick(hdraw::Role::Text, L.text);
	L.chipBg = hdraw::pick(hdraw::Role::Accent, L.chipBg);
	L.chipFg = hdraw::pick(hdraw::Role::Light, L.chipFg);
	p.setOpacity(1);
	const double bh = L.h * s;
	const QRectF band = L.top ? QRectF(0, -bh * (1 - e), W, bh) : QRectF(0, H - bh * e, W, bh);
	p.setPen(Qt::NoPen);
	{
		QPainterPath bandPath;
		bandPath.addRect(band);
		hdraw::fillShape(p, bandPath, L.band);
	}
	const QString label = (g.title.isEmpty() ? QString("Info") : g.title).toUpper();
	const double fs = L.h >= 80 ? 1.2 : L.h < 50 ? 0.85 : 1.0;
	const QFont lf = font("Sora", 22 * s * fs, QFont::Bold, 2 * s);
	const double lw = L.chip == 2 ? 0 : QFontMetricsF(lf).horizontalAdvance(label) + 44 * s;
	QRectF chip;
	if (L.chip == 1)
		chip = QRectF(0, band.top(), lw + 30 * s, bh);
	else
		chip = QRectF(32 * s, band.top() + bh * 0.19, lw, bh * 0.62);
	const QFont tf = font("DM Sans", 29 * s * fs, QFont::Medium);
	const double textLeft = L.chip == 2 ? 32 * s : chip.right() + 24 * s;
	const QString txt = g.text + QString("     %1     ").arg(QString::fromUtf8(L.sep));
	const double tw = std::max(1.0, QFontMetricsF(tf).horizontalAdvance(txt));
	const double off = std::fmod(t * L.speed * s, tw);
	p.save();
	p.setClipRect(QRectF(textLeft, band.top(), W - textLeft, bh));
	p.setPen(L.text);
	p.setFont(tf);
	for (double x = textLeft - off; x < W; x += tw)
		p.drawText(QRectF(x, band.top(), tw + 4, bh), Qt::AlignLeft | Qt::AlignVCenter, txt);
	p.restore();
	if (L.chip == 2)
		return;
	if (L.chip == 3) {
		sticker(p, QPointF(32 * s + lw / 2, band.center().y() - 2 * s), label, L.chipBg, L.chipFg, s * fs * 1.1, -4);
		return;
	}
	p.setBrush(L.chipBg);
	if (L.chip == 1) {
		QPainterPath path;
		path.moveTo(chip.left(), chip.top());
		path.lineTo(chip.right(), chip.top());
		path.lineTo(chip.right() - 18 * s, chip.bottom());
		path.lineTo(chip.left(), chip.bottom());
		path.closeSubpath();
		p.drawPath(path);
	} else {
		p.drawRoundedRect(chip, chip.height() / 2, chip.height() / 2);
	}
	p.setPen(L.chipFg);
	p.setFont(lf);
	p.drawText(L.chip == 1 ? chip.adjusted(0, 0, -18 * s, 0) : chip, Qt::AlignCenter, label);
}


// ---------------------------------------------------------------- room screens

namespace {
struct ScreenLook {
	const char *id, *label;
	int layout;
	QColor bg, text, ref, accent, card;
};
const QVector<ScreenLook> &screenList()
{
	static const QColor W = Qt::white;
	static const QVector<ScreenLook> list = {
		{"", "Nuit classique", 0, kNight, W, kSky, kBlue, kNightLight},
		{"bleu", "Bleu électrique", 0, kBlue, W, kNight, W, kNight},
		{"blanc", "Blanc lumineux", 0, W, kNight, kBlue, kBlue, W},
		{"gauche_nuit", "Grande référence, nuit", 1, kNight, W, kSky, kBlue, kNightLight},
		{"gauche_bleu", "Grande référence, bleu", 1, kBlue, W, W, kNight, kNight},
		{"signature_nuit", "Signature en bas, nuit", 2, kNight, W, kSky, kBlue, kNightLight},
		{"signature_rouge", "Signature en bas, rouge", 2, kRed, W, kNight, W, kNight},
		{"colonne_bleue", "Colonne bleue", 3, kNight, W, W, kBlue, kNightLight},
		{"colonne_rouge", "Colonne rouge sur blanc", 3, W, kNight, W, kRed, W},
		{"carte_bleu", "Carte nuit sur bleu", 4, kBlue, W, kSky, kBlue, kNight},
		{"carte_blanche", "Carte blanche sur nuit", 4, kNight, kNight, kBlue, kBlue, W},
		{"guillemets_nuit", "Guillemets, nuit", 5, kNight, W, kSky, kBlue, kNightLight},
		{"guillemets_bleu", "Guillemets, bleu", 5, kBlue, W, kNight, W, kNight},
		{"cadre_nuit", "Cadre bleu, nuit", 6, kNight, W, W, kBlue, kNightLight},
		{"cadre_blanc", "Cadre bleu, blanc", 6, W, kNight, W, kBlue, W},
		{"bande_bleue", "Bande basse bleue", 7, kNight, W, kNight, kSky, kBlue},
		{"bande_blanche", "Bande basse blanche", 7, kNight, kNight, W, kBlue, W},
		{"tiers_haut", "Texte en haut (scène devant)", 8, kNight, W, kSky, kBlue, kNightLight},
		{"numero_nuit", "Grand numéro, nuit", 9, kNight, W, kSky, kBlue, kNightLight},
		{"numero_ciel", "Grand numéro, bleu ciel", 9, kSky, kNight, kNight, W, kSky},
	};
	return list;
}
const ScreenLook &screenLook(const QString &id)
{
	for (const ScreenLook &l : screenList())
		if (id == l.id)
			return l;
	return screenList().first();
}
bool light(const QColor &c) { return c.lightnessF() > 0.6; }
} // namespace

QVector<Choice> screenLooks()
{
	QVector<Choice> out;
	out.append({"design", T("Le design du verset, en grand")});
	for (const ScreenLook &l : screenList())
		out.append({l.id, T(l.label)});
	return out;
}

void paintScreen(QPainter &p, const QSize &size, const QString &lookId, const Graphic *verse, double e,
		 const QPixmap &logo, const QPixmap &ribbon)
{
	if (lookId == "design") {
		// The room screen carries the same design as the verse on the
		// stream, larger, centred on a night background in the team's colours.
		const double W = size.width(), H = size.height();
		const double s = H / 1080.0 * 1.5;
		p.save();
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::TextAntialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		const PersoScope scope(verse ? &verse->perso : nullptr);
		const QColor bg0 = pick(Role::Fill, kNight);
		QRadialGradient rg(QPointF(W * 0.3, H * 0.2), W * 0.9);
		rg.setColorAt(0, QColor::fromRgbF(bg0.redF() * 0.7 + pick(Role::Accent, kBlue).redF() * 0.3,
						  bg0.greenF() * 0.7 + pick(Role::Accent, kBlue).greenF() * 0.3,
						  bg0.blueF() * 0.7 + pick(Role::Accent, kBlue).blueF() * 0.3));
		rg.setColorAt(1, bg0.darker(140));
		p.fillRect(QRectF(0, 0, W, H), rg);
		if (!ribbon.isNull()) {
			p.setOpacity(0.08);
			const double rh = H * 1.1;
			const double rw = rh * ribbon.width() / std::max(1, ribbon.height());
			p.drawPixmap(QRectF(W - rw * 0.75, H * -0.05, rw, rh), ribbon, QRectF(ribbon.rect()));
			p.setOpacity(1);
		}
		if (!logo.isNull()) {
			const double lh = 54 * H / 1080.0;
			p.drawPixmap(QRectF(48 * H / 1080.0, 40 * H / 1080.0, lh * logo.width() / std::max(1, logo.height()), lh),
				     logo, QRectF(logo.rect()));
		}
		if (verse && !verse->text.isEmpty()) {
			Graphic g = *verse;
			if (!isVerseDesign(g.style))
				g.style = "nuit_puce";
			setComposedOnRoomScreen(true);
			const QRectF box = paintVerseLower(nullptr, g.style, g, W, H, s);
			const double bottom = H / 2 + box.height() / 2 + 20 * H / 1080.0;
			p.setOpacity(ease(float(e)));
			paintVerseLower(&p, g.style, g, W, bottom, s);
			setComposedOnRoomScreen(false);
		}
		p.restore();
		return;
	}
	const ScreenLook &L = screenLook(lookId);
	const double W = size.width(), H = size.height();
	const double s = H / 1080.0;
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.fillRect(QRectF(0, 0, W, H), L.bg);
	if (!ribbon.isNull() && L.layout != 3 && L.layout != 7) {
		p.setOpacity(light(L.bg) ? 0.06 : 0.07);
		const double rh = H * 1.1;
		const double rw = rh * ribbon.width() / std::max(1, ribbon.height());
		p.drawPixmap(QRectF(W - rw * 0.75, H * -0.05, rw, rh), ribbon, QRectF(ribbon.rect()));
		p.setOpacity(1);
	}
	const bool has = verse && !verse->text.isEmpty();
	auto bar = [&](double cx, double y, double w) {
		p.setPen(Qt::NoPen);
		p.setBrush(L.accent);
		p.drawRoundedRect(QRectF(cx - w / 2, y, w, 6 * s), 3 * s, 3 * s);
	};
	if (has) {
		p.setOpacity(ease(float(e)));
		const QString ref = verse->title.toUpper();
		const QString text = verse->text;
		switch (L.layout) {
		case 1: {
			p.setPen(L.ref);
			p.setFont(font("Sora", 70 * s, QFont::Bold));
			p.drawText(QRectF(W * 0.1, H * 0.1, W * 0.8, 100 * s), Qt::AlignLeft | Qt::AlignVCenter, verse->title);
			p.setPen(Qt::NoPen);
			p.setBrush(L.accent);
			p.drawRoundedRect(QRectF(W * 0.1, H * 0.1 + 112 * s, 110 * s, 8 * s), 4 * s, 4 * s);
			const QSizeF box(W * 0.8, H * 0.56);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 80 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF(W * 0.1, H * 0.3 + (box.height() - th) / 2, box.width(), th), false);
			break;
		}
		case 2: {
			const QSizeF box(W * 0.78, H * 0.58);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 84 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF((W - box.width()) / 2, H * 0.12 + (box.height() - th) / 2, box.width(), th), true);
			p.setPen(L.ref);
			p.setFont(font("Sora", 44 * s, QFont::DemiBold, 4 * s));
			p.drawText(QRectF(W * 0.1, H * 0.76, W * 0.8, 70 * s), Qt::AlignRight | Qt::AlignVCenter,
				   QStringLiteral("—  ") + ref);
			break;
		}
		case 3: {
			const double cw = W * 0.3;
			p.fillRect(QRectF(0, 0, cw, H), L.accent);
			p.setPen(Qt::white);
			p.setFont(font("Sora", 60 * s, QFont::Bold));
			p.drawText(QRectF(W * 0.04, 0, cw - W * 0.07, H), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, verse->title);
			const QSizeF box(W * 0.6, H * 0.72);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 78 * s, 28 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF(cw + W * 0.05, (H - th) / 2, box.width(), th), false);
			break;
		}
		case 4: {
			const QRectF card(W * 0.08, H * 0.12, W * 0.84, H * 0.72);
			p.setPen(Qt::NoPen);
			p.setBrush(L.card);
			p.drawRoundedRect(card, 46 * s, 46 * s);
			p.setPen(L.ref);
			p.setFont(font("Sora", 38 * s, QFont::DemiBold, 5 * s));
			p.drawText(QRectF(card.left(), card.top() + 50 * s, card.width(), 60 * s), Qt::AlignCenter, ref);
			bar(W / 2, card.top() + 120 * s, 80 * s);
			const QSizeF box(card.width() * 0.84, card.height() - 230 * s);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 76 * s, 28 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf,
				    QRectF(card.center().x() - box.width() / 2, card.top() + 160 * s + (box.height() - th) / 2,
					   box.width(), th),
				    true);
			sticker(p, QPointF(card.right() - 160 * s, card.top()), verse->tag, kRed, Qt::white, s * 1.6, -5);
			break;
		}
		case 5: {
			p.setPen(L.accent);
			p.setFont(font("Sora", 460 * s, QFont::Bold));
			p.drawText(QRectF(W * 0.05, -H * 0.08, W * 0.4, H * 0.6), Qt::AlignLeft | Qt::AlignTop, QStringLiteral("“"));
			const QSizeF box(W * 0.72, H * 0.56);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 80 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF(W * 0.17, H * 0.22 + (box.height() - th) / 2, box.width(), th), false);
			p.setPen(Qt::NoPen);
			p.setBrush(L.accent);
			p.drawRoundedRect(QRectF(W * 0.17, H * 0.84, 70 * s, 6 * s), 3 * s, 3 * s);
			p.setPen(L.ref);
			p.setFont(font("Sora", 40 * s, QFont::DemiBold, 4 * s));
			p.drawText(QRectF(W * 0.17 + 96 * s, H * 0.84 - 30 * s, W * 0.6, 66 * s), Qt::AlignLeft | Qt::AlignVCenter, ref);
			break;
		}
		case 6: {
			const QRectF frame(46 * s, 46 * s, W - 92 * s, H - 92 * s);
			p.setPen(QPen(L.accent, 7 * s));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(frame, 36 * s, 36 * s);
			const QFont cf = font("Sora", 34 * s, QFont::Bold, 4 * s);
			const double cw = QFontMetricsF(cf).horizontalAdvance(ref) + 80 * s;
			const QRectF chip((W - cw) / 2, frame.top() - 34 * s, cw, 68 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(L.accent);
			p.drawRoundedRect(chip, 34 * s, 34 * s);
			p.setPen(L.ref);
			p.setFont(cf);
			p.drawText(chip, Qt::AlignCenter, ref);
			const QSizeF box(W * 0.76, H * 0.64);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 82 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF((W - box.width()) / 2, (H - th) / 2 + 20 * s, box.width(), th), true);
			break;
		}
		case 7: {
			const QRectF band(0, H * 0.5, W, H * 0.5);
			p.fillRect(band, L.card);
			const QSizeF box(W * 0.84, band.height() * 0.66);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 72 * s, 28 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF(W * 0.08, band.top() + 90 * s + (box.height() - th) / 2, box.width(), th), false);
			sticker(p, QPointF(W * 0.08 + 170 * s, band.top()), verse->title, light(L.card) ? kBlue : kNight,
				Qt::white, s * 2.0, -4);
			if (!logo.isNull()) {
				const double lh = 90 * s, lw = lh * logo.width() / std::max(1, logo.height());
				p.drawPixmap(QRectF((W - lw) / 2, H * 0.25 - lh / 2, lw, lh), logo, QRectF(logo.rect()));
			}
			break;
		}
		case 8: {
			p.setPen(L.ref);
			p.setFont(font("Sora", 36 * s, QFont::DemiBold, 5 * s));
			p.drawText(QRectF(0, H * 0.05, W, 56 * s), Qt::AlignCenter, ref);
			bar(W / 2, H * 0.05 + 66 * s, 70 * s);
			const QSizeF box(W * 0.86, H * 0.36);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 72 * s, 28 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF((W - box.width()) / 2, H * 0.14, box.width(), th), true);
			break;
		}
		case 9: {
			const QString num = verse->title.section(' ', -1);
			p.setPen(withAlpha(L.accent, light(L.bg) ? 0.5 : 0.22));
			p.setFont(font("Sora", 330 * s, QFont::Bold));
			p.drawText(QRectF(0, H * 0.02, W - 60 * s, 420 * s), Qt::AlignRight | Qt::AlignTop, num);
			p.setPen(L.ref);
			p.setFont(font("Sora", 40 * s, QFont::DemiBold, 5 * s));
			p.drawText(QRectF(W * 0.08, H * 0.1, W * 0.8, 60 * s), Qt::AlignLeft | Qt::AlignVCenter, ref);
			const QSizeF box(W * 0.62, H * 0.6);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 76 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF(W * 0.08, H * 0.26 + (box.height() - th) / 2, box.width(), th), false);
			break;
		}
		default: {
			p.setPen(L.ref);
			p.setFont(font("Sora", 40 * s, QFont::DemiBold, 5 * s));
			p.drawText(QRectF(0, H * 0.14, W, 60 * s), Qt::AlignCenter, ref);
			bar(W / 2, H * 0.14 + 76 * s, 80 * s);
			const QSizeF box(W * 0.78, H * 0.56);
			const QFont tf = fitFont(text, "Sora", QFont::Light, 84 * s, 30 * s, box);
			const double th = wrapHeight(text, tf, box.width());
			p.setPen(L.text);
			drawWrapped(p, text, tf, QRectF((W - box.width()) / 2, H * 0.27 + (box.height() - th) / 2, box.width(), th), true);
			break;
		}
		}
	}
	if (!logo.isNull() && !(has && L.layout == 7)) {
		p.setOpacity(has ? 0.55 : 0.9);
		const double lh = (has ? 54 : 120) * s;
		const double lw = lh * logo.width() / std::max(1, logo.height());
		double x = (W - lw) / 2;
		if (has && (L.layout == 1 || L.layout == 5 || L.layout == 9))
			x = W * 0.9 - lw;
		if (has && L.layout == 3)
			x = W * 0.3 + (W * 0.7 - lw) / 2;
		const double y = has ? H - (L.layout == 6 ? 90 : 54) * s - lh : (H - lh) / 2;
		if (light(L.bg)) { // a white logo would vanish: put it on a night pill
			p.setOpacity(0.9);
			p.setPen(Qt::NoPen);
			p.setBrush(kNight);
			const QRectF pill(x - lh * 0.4, y - lh * 0.22, lw + lh * 0.8, lh * 1.44);
			p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
		}
		p.drawPixmap(QRectF(x, y, lw, lh), logo, QRectF(logo.rect()));
	}
	p.restore();
}

// ---------------------------------------------------------------- speaker return

QVector<Choice> returnLooks()
{
	return {{"", T("Classique : programme et infos")},
		{"prompteur", T("Prompteur : le verset en très grand")},
		{"horloge", T("Horloge géante")},
		{"programme", T("Programme plein écran, infos en bas")},
		{"note", T("Message de la régie en très grand")},
		{"suivant", T("Verset et verset suivant")},
		{"minuteur", T("Durée du direct en grand")},
		{"haut_bas", T("Programme en haut, verset en bas")},
		{"tableau", T("Tableau de bord en 4 cases")},
		{"clair", T("Clair, pour une salle lumineuse")}};
}

QRectF paintReturn(QPainter &p, const QSize &size, const QString &look, const ReturnInfo &in, const QPixmap &logo)
{
	const double W = size.width(), H = size.height();
	const double s = std::min(W / 1920.0, H / 1080.0);
	const bool clair = look == "clair";
	const QColor bg = clair ? QColor(Qt::white) : kNight, fg = clair ? kNight : QColor(Qt::white);
	const QColor dim = clair ? QColor("#5A6488") : QColor("#8A95C9"), sky = clair ? kBlue : kSky;
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.fillRect(QRectF(0, 0, W, H), bg);
	const QString liveTime = QTime(0, 0).addMSecs(int(in.liveMs)).toString("hh:mm:ss");
	auto eyebrow = [&](const QRectF &r, const QString &t) {
		p.setPen(dim);
		p.setFont(font("DM Sans", 17 * s, QFont::Bold, 3 * s));
		p.drawText(r, Qt::AlignLeft | Qt::AlignTop, t);
	};
	auto clock = [&](const QRectF &r, double px, Qt::Alignment al) {
		p.setPen(fg);
		p.setFont(font("Sora", px * s, QFont::Light));
		p.drawText(r, al | Qt::AlignVCenter, in.clock);
	};
	auto liveChip = [&](const QPointF &at, double k, bool right) {
		const QString t = in.live ? T("●  EN DIRECT  ") + liveTime : T("Hors antenne");
		const QFont f = font("Sora", 24 * s * k, QFont::Bold);
		const double w = QFontMetricsF(f).horizontalAdvance(t) + 44 * s * k, h = 52 * s * k;
		const QRectF r(right ? at.x() - w : at.x(), at.y(), w, h);
		p.setPen(Qt::NoPen);
		p.setBrush(in.live ? kRed : (clair ? QColor("#E6EAF7") : kNightLight));
		p.drawRoundedRect(r, h / 2, h / 2);
		p.setPen(in.live ? QColor(Qt::white) : dim);
		p.setFont(f);
		p.drawText(r, Qt::AlignCenter, t);
	};
	auto textBlock = [&](const QRectF &r, const QString &ref, const QString &text, double maxPx, const QColor &c,
			     bool center = false) {
		double y = r.top();
		if (!ref.isEmpty()) {
			p.setPen(sky);
			const QFont rf = font("Sora", std::max(20.0, maxPx * 0.42) * s, QFont::DemiBold, 3 * s);
			p.setFont(rf);
			p.drawText(QRectF(r.left(), y, r.width(), QFontMetricsF(rf).height()),
				   (center ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter, ref.toUpper());
			y += QFontMetricsF(rf).height() + 14 * s;
		}
		if (text.isEmpty())
			return;
		const QSizeF box(r.width(), std::max(10.0, r.bottom() - y));
		const QFont tf = fitFont(text, "Sora", QFont::Light, maxPx * s, 18 * s, box);
		p.setPen(c);
		drawWrapped(p, text, tf, QRectF(r.left(), y, r.width(), box.height()), center);
	};
	auto program = [&](const QRectF &area) {
		double w = area.width(), h = w * 9 / 16;
		if (h > area.height()) {
			h = area.height();
			w = h * 16 / 9;
		}
		const QRectF r(area.left() + (area.width() - w) / 2, area.top() + (area.height() - h) / 2, w, h);
		QPainterPath clip;
		clip.addRoundedRect(r, 18 * s, 18 * s);
		p.save();
		p.setClipPath(clip);
		p.fillRect(r, Qt::black);
		if (!in.program.isNull())
			p.drawImage(r, in.program);
		p.restore();
		return r;
	};
	const QString note = in.note.isEmpty() ? QString("—") : in.note;
	const QString verseRef = in.verseRef, verseText = in.verseText.isEmpty() && in.verseRef.isEmpty()
								  ? (in.name.isEmpty() ? T("Rien à l'écran pour l'instant") : in.name)
								  : in.verseText;
	const double m = 44 * s;
	QRectF prog;
	if (look == "prompteur") {
		clock(QRectF(m, m * 0.6, 400 * s, 80 * s), 64, Qt::AlignLeft);
		liveChip(QPointF(W - m, m * 0.6 + 14 * s), 1, true);
		const double noteH = in.note.isEmpty() ? 0 : 150 * s;
		textBlock(QRectF(m * 2, 170 * s, W - 4 * m, H - 210 * s - noteH), verseRef, verseText, 110, fg, true);
		if (noteH > 0) {
			const QRectF band(0, H - noteH, W, noteH);
			p.fillRect(band, kRed);
			p.setPen(Qt::white);
			p.setFont(font("Sora", 54 * s, QFont::Bold));
			p.drawText(band.adjusted(m, 0, -m, 0), Qt::AlignCenter | Qt::TextWordWrap, in.note);
		}
	} else if (look == "horloge") {
		p.setPen(fg);
		p.setFont(font("Sora", 330 * s, QFont::Light));
		p.drawText(QRectF(0, H * 0.12, W, H * 0.45), Qt::AlignCenter, in.clock);
		p.setPen(in.live ? kRed : dim);
		p.setFont(font("Sora", 72 * s, QFont::DemiBold));
		p.drawText(QRectF(0, H * 0.56, W, 110 * s), Qt::AlignCenter,
			   in.live ? T("EN DIRECT  ") + liveTime : T("Hors antenne"));
		eyebrow(QRectF(m * 2, H * 0.74, W, 30 * s), T("NOTE DE LA RÉGIE"));
		p.setPen(sky);
		p.setFont(font("Sora", 48 * s, QFont::DemiBold));
		p.drawText(QRectF(m * 2, H * 0.74 + 34 * s, W - 4 * m, H * 0.2), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
	} else if (look == "programme") {
		const QRectF bar(0, H - 220 * s, W, 220 * s);
		const double ph = bar.top(), pw = std::min(W, ph * 16 / 9);
		prog = program(QRectF((W - pw) / 2, 0, pw, ph));
		p.fillRect(bar, withAlpha(kNight, 0.88));
		textBlock(QRectF(m, bar.top() + 26 * s, W * 0.62, bar.height() - 40 * s), verseRef, verseText, 40, Qt::white);
		p.setPen(Qt::white);
		p.setFont(font("Sora", 84 * s, QFont::Light));
		p.drawText(QRectF(W * 0.66, bar.top() + 10 * s, W * 0.34 - m, 110 * s), Qt::AlignRight | Qt::AlignVCenter, in.clock);
		liveChip(QPointF(W - m, bar.top() + 130 * s), 0.9, true);
		if (!in.note.isEmpty()) {
			const QFont nf = font("Sora", 40 * s, QFont::Bold);
			const double nw = std::min(W - 2 * m, QFontMetricsF(nf).horizontalAdvance(in.note) + 60 * s);
			const QRectF n((W - nw) / 2, m, nw, 76 * s);
			p.setPen(Qt::NoPen);
			p.setBrush(kRed);
			p.drawRoundedRect(n, 38 * s, 38 * s);
			p.setPen(Qt::white);
			p.setFont(nf);
			p.drawText(n, Qt::AlignCenter, in.note);
		}
	} else if (look == "note") {
		clock(QRectF(m, m * 0.6, 400 * s, 80 * s), 60, Qt::AlignLeft);
		liveChip(QPointF(W - m, m * 0.6 + 14 * s), 1, true);
		if (!in.note.isEmpty()) {
			p.setPen(QPen(kRed, 12 * s));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(QRectF(m, 150 * s, W - 2 * m, H - 200 * s), 40 * s, 40 * s);
			const QSizeF box(W - 6 * m, H - 320 * s);
			const QFont nf = fitFont(in.note, "Sora", QFont::Bold, 170 * s, 40 * s, box);
			const double th = wrapHeight(in.note, nf, box.width());
			p.setPen(fg);
			drawWrapped(p, in.note, nf, QRectF(3 * m, 150 * s + (H - 200 * s - th) / 2, box.width(), th), true);
		} else {
			p.setPen(dim);
			p.setFont(font("Sora", 60 * s, QFont::Light));
			p.drawText(QRectF(0, H * 0.3, W, 100 * s), Qt::AlignCenter, T("Pas de message de la régie"));
			textBlock(QRectF(W * 0.15, H * 0.48, W * 0.7, H * 0.4), verseRef, verseText, 44, fg, true);
		}
	} else if (look == "suivant") {
		clock(QRectF(m, m * 0.6, 400 * s, 80 * s), 60, Qt::AlignLeft);
		liveChip(QPointF(W - m, m * 0.6 + 14 * s), 1, true);
		eyebrow(QRectF(m * 2, 150 * s, W, 30 * s), T("À L'ÉCRAN"));
		textBlock(QRectF(m * 2, 190 * s, W - 4 * m, H * 0.52), verseRef, verseText, 80, fg);
		p.fillRect(QRectF(m * 2, H * 0.7, W - 4 * m, 2 * s), withAlpha(dim, 0.6));
		eyebrow(QRectF(m * 2, H * 0.72, W, 30 * s), T("VERSET SUIVANT"));
		textBlock(QRectF(m * 2, H * 0.72 + 40 * s, W - 4 * m, H * 0.28 - 70 * s), in.nextRef,
			  in.nextText.isEmpty() && in.nextRef.isEmpty() ? T("Fin de la liste") : in.nextText, 42, dim);
	} else if (look == "minuteur") {
		eyebrow(QRectF(m * 2, H * 0.16, W, 30 * s), in.live ? T("DURÉE DU DIRECT") : T("HORS ANTENNE"));
		p.setPen(in.live ? kRed : fg);
		p.setFont(font("Sora", 220 * s, QFont::Light));
		p.drawText(QRectF(m * 2, H * 0.2, W * 0.66, 300 * s), Qt::AlignLeft | Qt::AlignVCenter, liveTime);
		p.setPen(dim);
		p.setFont(font("Sora", 60 * s, QFont::Light));
		p.drawText(QRectF(m * 2, H * 0.2 + 290 * s, W * 0.5, 80 * s), Qt::AlignLeft | Qt::AlignVCenter,
			   T("Il est ") + in.clock);
		prog = program(QRectF(W * 0.66, m, W * 0.34 - m, H * 0.3));
		eyebrow(QRectF(m * 2, H * 0.72, W, 30 * s), T("NOTE DE LA RÉGIE"));
		p.setPen(sky);
		p.setFont(font("Sora", 50 * s, QFont::DemiBold));
		p.drawText(QRectF(m * 2, H * 0.72 + 36 * s, W - 4 * m, H * 0.22), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
	} else if (look == "haut_bas") {
		prog = program(QRectF(m, m, W - 2 * m, H * 0.58 - m));
		const double top = H * 0.6;
		textBlock(QRectF(m * 2, top + 20 * s, W * 0.66, H - top - 60 * s), verseRef, verseText, 54, fg);
		clock(QRectF(W * 0.7, top + 10 * s, W * 0.3 - 2 * m, 140 * s), 110, Qt::AlignRight);
		liveChip(QPointF(W - 2 * m, top + 160 * s), 1, true);
		p.setPen(sky);
		p.setFont(font("Sora", 34 * s, QFont::DemiBold));
		p.drawText(QRectF(W * 0.7, top + 240 * s, W * 0.3 - 2 * m, H - top - 260 * s), Qt::AlignRight | Qt::AlignTop | Qt::TextWordWrap,
			   in.note);
	} else if (look == "tableau") {
		const double g = 24 * s, tw = (W - 2 * m - g) / 2, th = (H - 2 * m - g) / 2;
		const QRectF t1(m, m, tw, th), t2(m + tw + g, m, tw, th), t3(m, m + th + g, tw, th), t4(m + tw + g, m + th + g, tw, th);
		p.setPen(Qt::NoPen);
		p.setBrush(kNightLight);
		for (const QRectF &r : {t2, t3, t4})
			p.drawRoundedRect(r, 28 * s, 28 * s);
		prog = program(t1);
		clock(QRectF(t2.left() + 40 * s, t2.top() + 30 * s, t2.width() - 80 * s, t2.height() * 0.6), 190, Qt::AlignHCenter);
		liveChip(QPointF(t2.center().x() - 160 * s, t2.bottom() - 110 * s), 1.1, false);
		eyebrow(QRectF(t3.left() + 40 * s, t3.top() + 34 * s, t3.width(), 30 * s), T("NOTE DE LA RÉGIE"));
		p.setPen(sky);
		p.setFont(font("Sora", 52 * s, QFont::DemiBold));
		p.drawText(t3.adjusted(40 * s, 80 * s, -40 * s, -30 * s), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
		eyebrow(QRectF(t4.left() + 40 * s, t4.top() + 34 * s, t4.width(), 30 * s), T("À L'ÉCRAN"));
		textBlock(t4.adjusted(40 * s, 80 * s, -40 * s, -30 * s), verseRef, verseText, 46, Qt::white);
	} else if (look == "clair") {
		clock(QRectF(m * 2, m, 600 * s, 200 * s), 170, Qt::AlignLeft);
		liveChip(QPointF(W - 2 * m, m + 70 * s), 1.2, true);
		eyebrow(QRectF(m * 2, 290 * s, W, 30 * s), T("À L'ÉCRAN"));
		textBlock(QRectF(m * 2, 330 * s, W - 4 * m, H * 0.46), verseRef, verseText, 76, fg);
		eyebrow(QRectF(m * 2, H * 0.8, W, 30 * s), T("NOTE DE LA RÉGIE"));
		p.setPen(kRed);
		p.setFont(font("Sora", 50 * s, QFont::Bold));
		p.drawText(QRectF(m * 2, H * 0.8 + 36 * s, W - 4 * m, H * 0.16), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
	} else { // classic
		prog = program(QRectF(m, m, W * 0.6, H - 2 * m));
		const double x = m + W * 0.6 + 40 * s, cw = W - x - m;
		clock(QRectF(x, m, cw, 140 * s), 120, Qt::AlignLeft);
		liveChip(QPointF(x, m + 150 * s), 1, false);
		eyebrow(QRectF(x, m + 250 * s, cw, 30 * s), T("NOTE DE LA RÉGIE"));
		p.setPen(sky);
		p.setFont(font("Sora", 44 * s, QFont::DemiBold));
		p.drawText(QRectF(x, m + 286 * s, cw, 200 * s), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
		eyebrow(QRectF(x, m + 510 * s, cw, 30 * s), T("À L'ÉCRAN"));
		textBlock(QRectF(x, m + 550 * s, cw, H - m - (m + 550 * s)), verseRef, verseText, 34, fg);
	}
	if (!logo.isNull() && look != "programme" && look != "tableau") {
		const double lh = 40 * s, lw = lh * logo.width() / std::max(1, logo.height());
		const QRectF lr(W - m - lw, H - m * 0.7 - lh, lw, lh);
		if (look == "clair") { // the white logo needs a night pill on the light screen
			p.setOpacity(0.85);
			p.setPen(Qt::NoPen);
			p.setBrush(kNight);
			const QRectF pill = lr.adjusted(-lh * 0.4, -lh * 0.22, lh * 0.4, lh * 0.22);
			p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
		}
		p.setOpacity(look == "clair" ? 0.85 : 0.5);
		p.drawPixmap(lr, logo, QRectF(logo.rect()));
	}
	p.restore();
	return prog;
}

// ---------------------------------------------------------------- library

const QVector<LibraryItem> &library()
{
	static QVector<LibraryItem> list;
	if (!list.isEmpty())
		return list;
	auto add = [](const QString &group, const QString &label, const Graphic &g) { list.append({group, label, g}); };
	// 10 logos: one per place and look.
	for (const Choice &c : logoStyles()) {
		Graphic g;
		g.kind = GraphicKind::Logo;
		g.style = c.id;
		g.animIn = g.animOut = "fondu";
		add("logo", c.label, g);
	}
	// 5 name bars.
	struct N {
		const char *style, *name, *role, *tag, *in;
	};
	const N names[] = {
		{"", "Grâce Mukendi", "Animatrice · StudioSpace", "Invitée", "gauche"},
		{"carte", "Pasteur Jean Kabasele", "Message du dimanche", "Orateur", "bas"},
		{"bande", "Dr Esther Ilunga", "Médecin, invitée du jour", "Invitée", "balayage"},
		{"centre", "Chorale Shekinah", "Louange et adoration", "Louange", "zoom"},
		{"souligne", "Patrick Mbuyi", "Journaliste · Kinshasa", "", "traine"},
	};
	for (const N &n : names) {
		Graphic g;
		g.kind = GraphicKind::NameBar;
		g.style = n.style;
		g.title = QString::fromUtf8(n.name);
		g.text = QString::fromUtf8(n.role);
		g.tag = QString::fromUtf8(n.tag);
		g.animIn = n.in;
		g.animOut = "fondu";
		const QString lbl = nameStyles().value(int(&n - names)).label;
		add("nom", lbl, g);
	}
	// 15 tickers, one per look, each with a ready message.
	struct K {
		const char *label, *text;
	};
	const K tickers[] = {
		{"Info", "Suivez-nous sur YouTube, Facebook, Instagram et TikTok · Partagez le direct autour de vous"},
		{"Annonce", "Réunion de prière mercredi à 18 h · Répétition de la chorale samedi à 15 h"},
		{"En direct", "Vous regardez le direct de StudioSpace · Écrivez-nous vos messages dans le chat"},
		{"Bienvenue", "Bienvenue à toutes et à tous · Merci d'être avec nous aujourd'hui"},
		{"Prière", "Envoyez vos sujets de prière dans le chat · L'équipe prie pour vous pendant le culte"},
		{"À venir", "Dimanche prochain : culte spécial jeunesse à 10 h · Concert de louange le 24 à 18 h"},
		{"Offrandes", "Pour soutenir l'œuvre : Mobile Money, carte bancaire ou à l'accueil · Merci pour votre générosité"},
		{"", "studiospace.me · Réservez votre studio · Live, podcast, émission"},
		{"Abonnez-vous", "Abonnez-vous à la chaîne et activez la cloche pour ne manquer aucun direct"},
		{"Programme", "10 h louange · 10 h 45 annonces · 11 h message · 12 h 15 prière et bénédiction"},
		{"Merci", "Merci d'avoir suivi ce direct · Retrouvez le replay sur notre chaîne"},
		{"Questions", "Posez vos questions dans le chat · Nos invités vous répondent en fin d'émission"},
		{"Pause", "Courte pause · Le direct reprend dans quelques instants, restez avec nous"},
		{"Contact", "Contact : contact@studiospace.me · Écrivez-nous aussi sur WhatsApp"},
		{"Événement", "Grande soirée de gala samedi à 19 h · Entrée libre, venez nombreux"},
	};
	const QVector<Choice> tk = tickerStyles();
	for (int i = 0; i < 15 && i < tk.size(); ++i) {
		Graphic g;
		g.kind = GraphicKind::Ticker;
		g.style = tk[i].id;
		g.title = QString::fromUtf8(tickers[i].label);
		g.text = QString::fromUtf8(tickers[i].text);
		add("defilant", tk[i].label, g);
	}
	// 20 verses (Louis Segond 1910), one per verse look and with an entrance each.
	struct V {
		const char *ref, *text, *in;
	};
	const V verses[] = {
		{"Jean 3:16", "Car Dieu a tant aimé le monde qu'il a donné son Fils unique, afin que quiconque croit en lui ne périsse point, mais qu'il ait la vie éternelle.", "bas"},
		{"Psaume 23:1", "L'Éternel est mon berger : je ne manquerai de rien.", "zoom"},
		{"Philippiens 4:13", "Je puis tout par celui qui me fortifie.", "eclat"},
		{"Jérémie 29:11", "Car je connais les projets que j'ai formés sur vous, dit l'Éternel, projets de paix et non de malheur, afin de vous donner un avenir et de l'espérance.", "machine"},
		{"Romains 8:28", "Nous savons, du reste, que toutes choses concourent au bien de ceux qui aiment Dieu, de ceux qui sont appelés selon son dessein.", "balayage"},
		{"Ésaïe 41:10", "Ne crains rien, car je suis avec toi ; ne promène pas des regards inquiets, car je suis ton Dieu ; je te fortifie, je viens à ton secours, je te soutiens de ma droite triomphante.", "ruban"},
		{"Proverbes 3:5", "Confie-toi en l'Éternel de tout ton cœur, et ne t'appuie pas sur ta sagesse.", "rideau"},
		{"Matthieu 11:28", "Venez à moi, vous tous qui êtes fatigués et chargés, et je vous donnerai du repos.", "gauche"},
		{"Josué 1:9", "Ne t'ai-je pas donné cet ordre : Fortifie-toi et prends courage ? Ne t'effraie point et ne t'épouvante point, car l'Éternel, ton Dieu, est avec toi dans tout ce que tu entreprendras.", "diagonale"},
		{"Psaume 46:2", "Dieu est pour nous un refuge et un appui, un secours qui ne manque jamais dans la détresse.", "mots"},
		{"Matthieu 6:33", "Cherchez premièrement le royaume et la justice de Dieu ; et toutes ces choses vous seront données par-dessus.", "fondu"},
		{"Jean 14:6", "Jésus lui dit : Je suis le chemin, la vérité, et la vie. Nul ne vient au Père que par moi.", "volet_bleu"},
		{"1 Corinthiens 13:4", "La charité est patiente, elle est pleine de bonté ; la charité n'est point envieuse ; la charité ne se vante point, elle ne s'enfle point d'orgueil.", "lignes"},
		{"Psaume 119:105", "Ta parole est une lampe à mes pieds, et une lumière sur mon sentier.", "sticker"},
		{"Hébreux 11:1", "Or la foi est une ferme assurance des choses qu'on espère, une démonstration de celles qu'on ne voit pas.", "bascule"},
		{"Romains 12:2", "Ne vous conformez pas au siècle présent, mais soyez transformés par le renouvellement de l'intelligence, afin que vous discerniez quelle est la volonté de Dieu, ce qui est bon, agréable et parfait.", "depliage"},
		{"Ésaïe 40:31", "Mais ceux qui se confient en l'Éternel renouvellent leur force. Ils prennent le vol comme les aigles ; ils courent, et ne se lassent point, ils marchent, et ne se fatiguent point.", "ascension"},
		{"Psaume 118:24", "C'est ici la journée que l'Éternel a faite : qu'elle soit pour nous un sujet d'allégresse et de joie !", "rebond"},
		{"Galates 5:22-23", "Mais le fruit de l'Esprit, c'est l'amour, la joie, la paix, la patience, la bonté, la bénignité, la fidélité, la douceur, la tempérance.", "reference"},
		{"Nombres 6:24-26", "Que l'Éternel te bénisse, et qu'il te garde ! Que l'Éternel fasse luire sa face sur toi, et qu'il t'accorde sa grâce ! Que l'Éternel tourne sa face vers toi, et qu'il te donne la paix !", "respiration"},
	};
	const QVector<Choice> vl = verseLooks();
	for (int i = 0; i < 20 && i < vl.size(); ++i) {
		Graphic g;
		g.kind = GraphicKind::Verse;
		g.style = vl[i].id;
		g.title = QString::fromUtf8(verses[i].ref);
		g.text = QString::fromUtf8(verses[i].text);
		g.tag = "Verset";
		g.animIn = verses[i].in;
		g.animOut = "fondu";
		add("verset", QString("%1 · %2").arg(g.title, vl[i].label), g);
	}
	return list;
}

} // namespace hstyle
