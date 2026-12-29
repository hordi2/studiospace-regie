#pragma once
#include <obs.h>
#include <QElapsedTimer>
#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QTimer>
#include <QVector>

class QPainter;

// One graphic of the habillage. Every kind has a fixed place on the picture,
// so only one graphic of each kind is on air at a time. Imported images are
// the exception: they are layers, and several can be on air together.
enum class GraphicKind { NameBar, Verse, Subtitle, Logo, LiveTag, Ticker, Image, Text };

// The team's own settings for a look (« Personnaliser »). Invalid colours and
// empty strings keep what the look draws by itself.
struct Perso {
	QColor fill, fill2, accent, accent2, light, text, ref;
	QString fond;   // "" (the look's), couleur, degrade, image, transparent
	QString image;  // background picture of the card (fond « image »)
	QString icone;  // replaces the look's picture (logo, emblem)
	QString police; // font family for every text of the graphic
	int texte = 100;    // letter size in % (on top of the whole graphic's size)
	int graisse = 0;    // 0 = the look's, 1 = thin, 2 = normal, 3 = bold, 4 = black
	bool italique = false;
	int echelle = 100; // size in %
	int dx = 0, dy = 0; // shift in pixels of a 1080 picture
	int angle = 0;      // rotation in degrees
	int msIn = 0, msOut = 0; // animation durations (0 = the animation's)
	bool isEmpty() const;
	QJsonObject toJson() const;
	static Perso fromJson(const QJsonObject &o);
};

struct Graphic {
	GraphicKind kind = GraphicKind::NameBar;
	QString title; // name, verse reference, ticker label, live tag text
	QString text;  // role, verse text, subtitle line, ticker text
	QString tag;   // small sticker (« Invité », « Verset »), subtitle language, logo or image file
	// Imported image: where it sits and its width in % of the picture.
	// Free text: where it sits and its letter size (pixels on a 1080 picture);
	// tag "sans" draws the text alone (with a shadow), otherwise on a pill.
	QString place = "plein"; // plein, hg, hd, bg, bd, centre, bc
	int size = 30;
	// Ready-made look and animations (habillagestyles.h); "" = the classic ones.
	QString style;
	QString animIn, animOut;
	QString textIn, textOut; // how the text itself comes in and goes out ("" = word by word)
	Perso perso;

	// Live state (not saved).
	bool onAir = false;
	float anim = 0; // 0 hidden … 1 fully shown
};

// The habillage of the program: name bars, verses, subtitles, logo, live tag
// and ticker. It is drawn by the app with QPainter in the charter style and
// placed above the program on its own output channel, so the stream, the
// recording and the program monitor all carry it, while the preview stays
// clean. Graphics slide or fade in and out.
class Habillage : public QObject {
	Q_OBJECT
public:
	static constexpr uint32_t kChannel = 63; // above everything else

	Habillage(uint32_t width, uint32_t height, QObject *parent = nullptr);
	~Habillage() override;

	static QString kindLabel(GraphicKind k);
	// How long the graphic takes to come in (or go out), in ms.
	static int animMsFor(const Graphic &g, bool entering);
	static QString kindId(GraphicKind k);
	static Graphic example(GraphicKind k);
	// Copies an image the team brings into the app's own folder, so the
	// habillage keeps working if the original file moves. Returns the copy.
	static QString importImage(const QString &file);
	static QStringList placeIds();
	static QJsonObject graphicToJson(const Graphic &g);
	static Graphic graphicFromJson(const QJsonObject &o);
	// « Mes modèles »: graphics the team customised and saved under a name,
	// reusable in every project (mes_modeles.json in the app's folder).
	static QVector<QPair<QString, Graphic>> myTemplates();
	static void saveTemplate(const QString &name, const Graphic &g);
	static void removeTemplate(const QString &name);
	static QString placeLabel(const QString &id);

	const QVector<Graphic> &graphics() const { return m_graphics; }
	void setUndo(class UndoStack *u) { m_undo = u; }
	// The graphics without their live state, and back (undo / redo).
	QVector<Graphic> plain() const;
	void restore(const QVector<Graphic> &list);
	int add(const Graphic &g);
	void update(int i, const Graphic &g); // keeps the live state
	void remove(int i);
	void setOnAir(int i, bool on);
	void toggle(int i) { setOnAir(i, !(i >= 0 && i < m_graphics.size() && m_graphics[i].onAir)); }
	void hideAll();
	// Next (+1) or previous (-1) verse of the list goes on air.
	void stepVerse(int direction);
	int onAirOfKind(GraphicKind k) const;

	// Message shown on the speaker's return screen only.
	QString speakerNote() const { return m_note; }
	void setSpeakerNote(const QString &n);

	// Ready-made looks of the room screen and of the speaker's return.
	QString screenLook() const { return m_screenLook; }
	void setScreenLook(const QString &id);
	QString returnLook() const { return m_returnLook; }
	void setReturnLook(const QString &id);
	// The verse after the one on air (for the speaker), or -1.
	int nextVerse() const;
	QPixmap logo() const { return m_logo; }
	QPixmap ribbon() const { return m_ribbon; }

	// The same habillage laid out for the vertical 9:16 picture.
	obs_source_t *verticalSource(const QSize &size);
	void setVerticalActive(const QSize &size, bool on);

	QSize canvasSize() const { return QSize(int(m_w), int(m_h)); }
	QImage frame() const { return m_frame; }

	// Draws the whole habillage, or one graphic fully shown (for the editor).
	void paint(QPainter &p, const QSize &size) const;
	void paintOne(QPainter &p, const QSize &size, const Graphic &g, float anim = 1) const;
	// Fixed time for the moving decorations (pictures of the catalogue); < 0 = live.
	void setFixedClock(double seconds) { m_fixedClock = seconds; }
	// The verse alone, full screen, for the projection in the room.
	void paintVerseFull(QPainter &p, const QSize &size, const Graphic *verse) const;

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void changed();      // list or texts changed: save
	void onAirChanged(); // something went on or off air
	void listReplaced(); // undo / redo replaced the whole list
	void looksChanged(); // room screen or speaker return template changed

private:
	void record(const QString &label, const QVector<Graphic> &before, const QString &key = {});
	class UndoStack *m_undo = nullptr;
	void tick();
	void render();
	void ensureRunning();
	float bottomInset(const QSize &size) const;
	float topInset(const QSize &size) const;

	uint32_t m_w, m_h;
	obs_source_t *m_source = nullptr;
	// Other picture shapes (9:16 first, then 1:1, 4:5), one overlay each.
	struct Shape {
		obs_source_t *source = nullptr;
		QImage frame, spare;
		bool active = false;
		bool stale = false; // not painted since no window showed it
	};
	QVector<Shape> m_shapes;
	bool m_vActive = false;
	QVector<Graphic> m_graphics;
	QString m_note;
	QString m_screenLook, m_returnLook;
	QImage m_frame, m_spare;
	QTimer m_staleCheck;
	QTimer m_timer;
	QElapsedTimer m_clock;
	double m_fixedClock = -1;
	qint64 m_lastTick = 0;
	QPixmap m_logo, m_ribbon, m_logoBlue;
};
