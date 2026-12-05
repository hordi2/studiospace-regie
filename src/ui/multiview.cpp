#include "multiview.h"
#include "i18n.h"
#include "core/studio.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QScreen>
#include <QStyle>
#include <QVBoxLayout>

static QLabel *mvLabel(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

MultiviewWindow::MultiviewWindow(Studio *studio, QWidget *parent) : QWidget(parent, Qt::Window), m_studio(studio)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(T("StudioSpace · Multiview"));
	setObjectName("mvRoot");
	setStyleSheet(theme::styleSheet() + R"(
QWidget#mvRoot { background: #070B24; }
QFrame#mvBig { background: black; border: 3px solid #FF3D57; border-radius: 16px; }
QFrame#mvBig[kind="preview"] { border-color: #22C55E; }
QFrame#mvTile { background: #0D1846; border: 3px solid transparent; border-radius: 12px; }
QFrame#mvTile[state="program"] { border-color: #FF3D57; }
QFrame#mvTile[state="preview"] { border-color: #22C55E; }
QLabel#mvName { font-family: "Sora"; font-weight: 700; font-size: 13px; }
QLabel#mvBadgeRed { background: #FF3D57; border-radius: 9px; padding: 2px 10px; font-weight: 700; font-size: 11px; }
QLabel#mvBadgeGreen { background: #22C55E; color: #070B24; border-radius: 9px; padding: 2px 10px; font-weight: 700; font-size: 11px; }
)");
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 14, 14, 14);
	root->setSpacing(12);

	auto *top = new QHBoxLayout;
	top->setSpacing(12);
	for (int k = 0; k < 2; ++k) {
		auto *f = new QFrame;
		f->setObjectName("mvBig");
		f->setProperty("kind", k == 0 ? "program" : "preview");
		auto *v = new QVBoxLayout(f);
		v->setContentsMargins(8, 8, 8, 8);
		v->setSpacing(6);
		v->addWidget(mvLabel(k == 0 ? T("●  PROGRAMME") : T("APERÇU"), k == 0 ? "mvBadgeRed" : "mvBadgeGreen"), 0,
			     Qt::AlignLeft);
		auto *d = new SourceDisplay;
		if (k == 0) {
			d->showProgram();
		} else {
			d->setSource(m_studio->shotSource(m_studio->preview()));
			connect(m_studio, &Studio::previewChanged, d,
				[this, d] { d->setSource(m_studio->shotSource(m_studio->preview())); });
		}
		v->addWidget(d, 1);
		top->addWidget(f, 1);
	}
	root->addLayout(top, 5);

	m_tiles = new QGridLayout;
	m_tiles->setSpacing(10);
	root->addLayout(m_tiles, 6);

	connect(m_studio, &Studio::shotsChanged, this, &MultiviewWindow::rebuild);
	connect(m_studio, &Studio::previewChanged, this, &MultiviewWindow::refreshStates);
	connect(m_studio, &Studio::programChanged, this, &MultiviewWindow::refreshStates);
	rebuild();
}

void MultiviewWindow::rebuild()
{
	for (QFrame *f : m_frames)
		f->deleteLater();
	m_frames.clear();
	const auto &shots = m_studio->shots();
	const int cols = shots.size() <= 8 ? 4 : shots.size() <= 15 ? 5 : 6;
	for (int i = 0; i < shots.size(); ++i) {
		auto *f = new QFrame;
		f->setObjectName("mvTile");
		auto *v = new QVBoxLayout(f);
		v->setContentsMargins(5, 5, 5, 5);
		v->setSpacing(4);
		auto *d = new SourceDisplay;
		d->setSource(m_studio->shotSource(i));
		d->setProperty("shot", i);
		d->installEventFilter(this);
		v->addWidget(d, 1);
		auto *name = mvLabel(QString("%1  ·  %2").arg(i + 1).arg(shots[i].name), "mvName");
		name->setProperty("shot", i);
		name->installEventFilter(this);
		v->addWidget(name);
		f->setProperty("shot", i);
		f->installEventFilter(this);
		f->setCursor(Qt::PointingHandCursor);
		m_tiles->addWidget(f, i / cols, i % cols);
		m_frames << f;
	}
	refreshStates();
}

void MultiviewWindow::refreshStates()
{
	for (int i = 0; i < m_frames.size(); ++i) {
		const char *state = i == m_studio->program() ? "program" : i == m_studio->preview() ? "preview" : "";
		m_frames[i]->setProperty("state", state);
		m_frames[i]->style()->unpolish(m_frames[i]);
		m_frames[i]->style()->polish(m_frames[i]);
	}
}

bool MultiviewWindow::eventFilter(QObject *o, QEvent *e)
{
	const QVariant shot = o->property("shot");
	if (shot.isValid()) {
		if (e->type() == QEvent::MouseButtonPress) {
			m_studio->setPreview(shot.toInt());
			return true;
		}
		if (e->type() == QEvent::MouseButtonDblClick) {
			m_studio->setPreview(shot.toInt());
			m_studio->cut();
			return true;
		}
	}
	return QWidget::eventFilter(o, e);
}

void MultiviewWindow::keyPressEvent(QKeyEvent *e)
{
	const int k = e->key();
	if (k >= Qt::Key_1 && k <= Qt::Key_9)
		m_studio->setPreview(k - Qt::Key_1);
	else if (k == Qt::Key_Space)
		m_studio->cut();
	else if (k == Qt::Key_Return || k == Qt::Key_Enter)
		m_studio->autoTransition();
	else if (k == Qt::Key_Escape && isFullScreen())
		showNormal();
	else
		QWidget::keyPressEvent(e);
}

void MultiviewWindow::placeOn(QScreen *screen, bool fullScreen)
{
	if (screen) {
		setGeometry(screen->availableGeometry().adjusted(40, 40, -40, -40));
		setScreen(screen);
	} else {
		resize(1400, 860);
	}
	if (fullScreen)
		showFullScreen();
	else
		showMaximized();
	raise();
	activateWindow();
}
