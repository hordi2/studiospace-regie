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
