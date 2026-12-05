#include "projection.h"
#include "i18n.h"
#include "core/broadcaster.h"
#include "core/habillage.h"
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

QLabel *makeLabel(const QString &text, const QString &style)
{
	auto *l = new QLabel(text);
	l->setStyleSheet(style);
	l->setWordWrap(true);
	return l;
}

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
	setCursor(Qt::BlankCursor);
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
		root->setContentsMargins(28, 24, 28, 24);
		auto *row = new QHBoxLayout;
		row->setSpacing(28);
		auto *frame = new QWidget;
		frame->setStyleSheet("background: black; border-radius: 18px;");
		auto *fl = new QVBoxLayout(frame);
		fl->setContentsMargins(0, 0, 0, 0);
		auto *d = new SourceDisplay;
		d->showProgram();
		fl->addWidget(d);
		row->addWidget(frame, 62);

		auto *side = new QVBoxLayout;
		side->setSpacing(14);
		m_clock = makeLabel("", "font-family: Sora; font-size: 96px; font-weight: 300;");
		m_live = makeLabel("", "");
		m_live->setWordWrap(false);
		side->addWidget(m_clock);
		side->addWidget(m_live, 0, Qt::AlignLeft);
		side->addSpacing(18);
		side->addWidget(makeLabel(T("NOTE DE LA RÉGIE"),
					  "color: #8A95C9; font-size: 15px; font-weight: 700; letter-spacing: 3px;"));
		m_note = makeLabel("", "font-family: Sora; font-size: 40px; font-weight: 600; color: #7EA6FF;");
		side->addWidget(m_note);
		side->addSpacing(18);
		side->addWidget(makeLabel(T("À L'ÉCRAN"),
					  "color: #8A95C9; font-size: 15px; font-weight: 700; letter-spacing: 3px;"));
		m_verse = makeLabel("", "font-family: Sora; font-size: 26px; font-weight: 300;");
		side->addWidget(m_verse);
		side->addStretch();
		row->addLayout(side, 38);
		root->addLayout(row);
		auto *t = new QTimer(this);
		connect(t, &QTimer::timeout, this, &ProjectionWindow::refreshSpeaker);
		t->start(500);
		connect(m_h, &Habillage::onAirChanged, this, &ProjectionWindow::refreshSpeaker);
		connect(m_h, &Habillage::changed, this, &ProjectionWindow::refreshSpeaker);
		refreshSpeaker();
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

void ProjectionWindow::refreshSpeaker()
{
	if (!m_clock)
		return;
	m_clock->setText(QTime::currentTime().toString("HH:mm"));
	if (m_b && m_b->streaming()) {
		m_live->setText(T("●  EN DIRECT  ") + QTime(0, 0).addMSecs(int(m_b->streamMs())).toString("hh:mm:ss"));
		m_live->setStyleSheet("background: #FF3D57; border-radius: 16px; padding: 8px 18px; font-family: Sora;"
				      " font-size: 22px; font-weight: 700;");
	} else {
		m_live->setText(T("Hors antenne"));
		m_live->setStyleSheet("background: #0D1846; border-radius: 16px; padding: 8px 18px; font-family: Sora;"
				      " font-size: 22px; font-weight: 700; color: #8A95C9;");
	}
	const QString note = m_h->speakerNote();
	m_note->setText(note.isEmpty() ? QString("—") : note);
	QStringList shown;
	for (const Graphic &g : m_h->graphics()) {
		if (!g.onAir)
			continue;
		if (g.kind == GraphicKind::Verse)
			shown << QString("<b>%1</b><br>%2").arg(g.title.toHtmlEscaped(), g.text.toHtmlEscaped());
		else if (g.kind == GraphicKind::NameBar)
			shown << QString("<b>%1</b> · %2").arg(g.title.toHtmlEscaped(), g.text.toHtmlEscaped());
		else if (g.kind == GraphicKind::Subtitle)
			shown << g.text.toHtmlEscaped();
	}
	m_verse->setText(shown.isEmpty() ? QString(T("Rien pour l'instant")) : shown.join("<br><br>"));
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
