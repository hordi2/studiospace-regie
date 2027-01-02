#include "safecursor.h"
#include "projection.h"
#include "i18n.h"
#include "core/broadcaster.h"
#include "core/habillage.h"
#include "core/habillagestyles.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QScreen>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// The verse being shown (or leaving the screen), for the room projection.
const Graphic *currentVerse(const Habillage *h)
{
	const Graphic *best = nullptr;
	for (const Graphic &g : h->graphics())
		if (g.kind == GraphicKind::Verse && g.anim > 0 && (!best || g.anim > best->anim || g.onAir))
			best = &g;
	return best;
}

class VersePane : public QWidget {
public:
	explicit VersePane(Habillage *h, QWidget *parent = nullptr) : QWidget(parent), m_h(h)
	{
		setAttribute(Qt::WA_OpaquePaintEvent);
		auto *t = new QTimer(this);
		connect(t, &QTimer::timeout, this, [this] {
			const Graphic *v = currentVerse(m_h);
			const QString key = v ? v->title + v->text + QString::number(v->anim) : QString();
			if (key != m_key) {
				m_key = key;
				update();
			}
		});
		t->start(33);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		m_h->paintVerseFull(p, size(), currentVerse(m_h));
	}

private:
	Habillage *m_h;
	QString m_key;
};

// The speaker's return screen, drawn from the chosen template; the programme
// plays in the place the template keeps for it.
class ReturnPane : public QWidget {
public:
	ReturnPane(Habillage *h, Broadcaster *b, QWidget *parent = nullptr) : QWidget(parent), m_h(h), m_b(b)
	{
		setAttribute(Qt::WA_OpaquePaintEvent);
		m_display = new SourceDisplay(this);
		m_display->showProgram();
		auto *t = new QTimer(this);
		connect(t, &QTimer::timeout, this, [this] { update(); });
		t->start(500);
		connect(m_h, &Habillage::onAirChanged, this, [this] { update(); });
		connect(m_h, &Habillage::changed, this, [this] { update(); });
		connect(m_h, &Habillage::looksChanged, this, [this] { update(); });
	}

	hstyle::ReturnInfo info() const
	{
		hstyle::ReturnInfo in;
		in.clock = QTime::currentTime().toString("HH:mm");
		in.live = m_b && m_b->streaming();
		in.liveMs = in.live ? m_b->streamMs() : 0;
		in.note = m_h->speakerNote();
		for (const Graphic &g : m_h->graphics()) {
			if (!g.onAir)
				continue;
			if (g.kind == GraphicKind::Verse) {
				in.verseRef = g.title;
				in.verseText = g.text;
			} else if (g.kind == GraphicKind::NameBar) {
				in.name = g.text.isEmpty() ? g.title : g.title + " · " + g.text;
			}
		}
		const int next = m_h->nextVerse();
		if (next >= 0) {
			in.nextRef = m_h->graphics()[next].title;
			in.nextText = m_h->graphics()[next].text;
		}
		return in;
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		const QRectF prog = hstyle::paintReturn(p, size(), m_h->returnLook(), info(), m_h->logo());
		const QRect r = prog.toAlignedRect();
		if (r.isEmpty()) {
			m_display->hide();
		} else {
			if (m_display->geometry() != r)
				m_display->setGeometry(r);
			m_display->show();
		}
	}

private:
	Habillage *m_h;
	Broadcaster *m_b;
	SourceDisplay *m_display;
};

} // namespace

QString ProjectionWindow::modeLabel(ProjectionMode m)
{
	switch (m) {
	case ProjectionMode::RoomProgram: return T("Salle · programme");
	case ProjectionMode::RoomVerses: return T("Salle · versets");
	case ProjectionMode::SpeakerReturn: return T("Retour orateur");
	}
	return {};
}

ProjectionWindow::ProjectionWindow(ProjectionMode mode, Habillage *habillage, Broadcaster *broadcaster,
				   QScreen *screen, bool fullScreen, QWidget *parent)
	: QWidget(parent, Qt::Window), m_mode(mode), m_h(habillage), m_b(broadcaster)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(T("StudioSpace · ") + modeLabel(mode));
	setStyleSheet("QWidget { background: #070B24; color: white; font-family: 'DM Sans'; }");
	setCursor(safeCursor(Qt::BlankCursor));
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);

	if (mode == ProjectionMode::RoomProgram) {
		auto *d = new SourceDisplay;
		d->showProgram();
		root->addWidget(d);
	} else if (mode == ProjectionMode::RoomVerses) {
		root->addWidget(new VersePane(m_h));
	} else {
		setCursor(Qt::ArrowCursor);
		root->addWidget(new ReturnPane(m_h, m_b));
	}

	if (screen)
		setGeometry(screen->geometry().adjusted(80, 80, -80, -80));
	else
		resize(1280, 720);
	if (fullScreen) {
		if (screen)
			setScreen(screen);
		showFullScreen();
	} else {
		show();
	}
	raise();
	activateWindow();
	setFocus();
}

void ProjectionWindow::keyPressEvent(QKeyEvent *e)
{
	if (e->key() == Qt::Key_Escape)
		close();
	else
		QWidget::keyPressEvent(e);
}

void ProjectionWindow::mouseDoubleClickEvent(QMouseEvent *)
{
	close();
}
