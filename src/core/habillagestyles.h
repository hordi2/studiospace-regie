#pragma once
#include <QColor>
#include <QFont>
#include <QImage>
#include <QPixmap>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QVector>

#include "habillage.h"

class QPainter;

// Drawing helpers shared by the habillage and its styles.
namespace hdraw {
extern const QColor kBlue, kNight, kNightLight, kSky, kRed;
float ease(float a);
QFont font(const char *family, double px, QFont::Weight w, double spacing = 0);
// Fonts the user added (.ttf / .otf), kept in AppData/polices and loaded at start.
QString fontsFolder();
void loadUserFonts();
// Copies the font file there and loads it; returns its family ("" if it is not a font).
QString importFont(const QString &file);
double wrapHeight(const QString &text, const QFont &f, double width, int *lines = nullptr);
// Part of the text shown (animations that write the verse).
struct Reveal {
	double chars = 1;     // 0..1 of the letters (or of the words)
	bool words = false;   // chars counts words
	double lines = 1;     // 0..1 of the lines
	double opacity = 1;   // of the text only
};
void drawWrapped(QPainter &p, const QString &text, const QFont &f, const QRectF &box, bool center,
		 const Reveal &r = Reveal());
QFont fitFont(const QString &text, const char *family, QFont::Weight w, double maxPx, double minPx, const QSizeF &box);
void sticker(QPainter &p, const QPointF &center, const QString &text, const QColor &bg, const QColor &fg, double s,
	     double angle);

// Time in seconds for decorations that keep moving while a graphic is shown.
void setClock(double seconds);
double clock();
// Progress of the entrance (0 → 1) or the exit (1 → 0) of the graphic being
// drawn, so each of its parts can arrive and leave in turn. 1 = fully shown.
void setPhase(double a);
double phase();
// The 20 ways the text itself comes in and goes out, word by word, letter by
// letter or line by line. "" = words fading in turn.
struct TextAnim {
	QString id, label;
};
const QVector<TextAnim> &textAnimations();
// Set while a graphic is drawn: its text's own progress (0 → 1 coming in,
// 1 → 0 going out). drawWrapped then animates each word, letter or line.
void setTextMotion(const QString &id, double progress, bool entering);
void clearTextMotion();

// The team's own settings of the graphic being drawn (nullptr = none). The
// looks ask for their colours and surfaces through pick() and fillShape().
void setPerso(const Perso *p);
const Perso *perso();
enum class Role { Fill, Fill2, Accent, Accent2, Light, Text, Ref };
QColor pick(Role role, const QColor &def);
// Fills the main surface of a look: its own brush, or the team's colour,
// gradient, picture or nothing (transparent). Accent shapes keep their brush
// unless the team chose an accent colour.
void fillShape(QPainter &p, const QPainterPath &path, const QBrush &def, bool accent = false);
// A looping video as pictures (imported banners, video backgrounds): the
// frame at the habillage clock, scaled to fit w×h. Null when not a video.
bool isVideoFile(const QString &file);
QImage videoFrame(const QString &file, int w, int h);
// Sets the perso for the lifetime of the object.
struct PersoScope {
	explicit PersoScope(const Perso *p);
	~PersoScope();
	const Perso *prev;
};
} // namespace hdraw

// The ready-made looks of the habillage: animations, verse looks, room
// screens, speaker returns, name bars, logos, tickers, and the library of
// graphics ready to use.
namespace hstyle {
struct Choice {
	QString id, label;
};

// Entrance and exit animations (verse and name bar). "" = the classic one.
struct Anim {
	QString id, label;
	int ms;
};
const QVector<Anim> &animations();
int animMs(const QString &id, int fallback);
struct AnimState {
	double opacity = 1;
	hdraw::Reveal reveal;
	double flash = 0;  // white light over the graphic
	double sweep = -1; // blue ribbon crossing it (0..1)
	double panel = -1; // blue panel rising over it (0..1)
	double ghost = 0;  // trail behind a fast move, in pixels
};
// Sets the painter (transform, clip) for progress a (0 hidden … 1 shown).
AnimState applyAnim(QPainter &p, const QString &id, double a, const QRectF &box, const QSizeF &canvas, double s);
void drawAnimOverlay(QPainter &p, const AnimState &st, const QRectF &box, double s);

// Verse at the bottom of the picture. With p null, only measures. Returns
// the graphic's box; bottom is where it stands.
QVector<Choice> verseLooks();
// The 20 rich designs (versedesigns.cpp), listed first in verseLooks().
QVector<Choice> verseDesigns();
bool isVerseDesign(const QString &id);
bool verseDesignMoves(const QString &id);
// The 50 composed designs (versedesigns2.cpp): every colour from the team's,
// text colour checked against its surface, own entrance and exit.
QVector<Choice> composedDesigns();
bool isComposed(const QString &id);
// On the room screen the composed designs are always centred.
void setComposedOnRoomScreen(bool on);
bool composedMoves(const QString &id);
QString composedAnim(const QString &id, bool in);
QRectF paintComposed(QPainter *p, const QString &id, const Graphic &g, double W, double bottom, double s,
		     const hdraw::Reveal &rv);
QRectF paintVerseDesign(QPainter *p, const QString &id, const Graphic &g, double W, double bottom, double s,
			const hdraw::Reveal &rv);
QRectF paintVerseLower(QPainter *p, const QString &look, const Graphic &g, double W, double bottom, double s,
		       const hdraw::Reveal &rv = hdraw::Reveal());

// Name bar, logo and ticker styles.
QVector<Choice> nameStyles();
QRectF paintName(QPainter *p, const QString &style, const Graphic &g, double W, double H, double s, double inset,
		 const QPixmap &ribbon);
QVector<Choice> logoStyles();
void paintLogo(QPainter &p, const QString &style, const QPixmap &logo, const QPixmap &ribbon, double W, double H,
	       double s, double e, double inset, double t);
QVector<Choice> tickerStyles();
bool tickerOnTop(const QString &style);
double tickerHeight(const QString &style, double s);
void paintTicker(QPainter &p, const QString &style, const Graphic &g, double W, double H, double s, double e, double t);

// The verse full screen, for the room.
QVector<Choice> screenLooks();
void paintScreen(QPainter &p, const QSize &size, const QString &look, const Graphic *verse, double e,
		 const QPixmap &logo, const QPixmap &ribbon);

// The speaker's return screen. Returns where the programme goes (empty: none).
struct ReturnInfo {
	QString clock;
	bool live = false;
	qint64 liveMs = 0;
	QString note;
	QString verseRef, verseText, nextRef, nextText, name;
	QImage program; // drawn in the programme's place when set (previews)
};
QVector<Choice> returnLooks();
QRectF paintReturn(QPainter &p, const QSize &size, const QString &look, const ReturnInfo &info, const QPixmap &logo);

// Graphics ready to use: 10 logos, 5 names, 15 tickers, 20 verses.
struct LibraryItem {
	QString group; // "logo", "nom", "defilant", "verset"
	QString label;
	Graphic g;
};
const QVector<LibraryItem> &library();
} // namespace hstyle
