#include "mainwindow.h"
#include "engine.h"
#include "previewwidget.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

// Charter colours (flat): blue #1A5BFF, night #070B24 / #0D1846, red #FF3D57, green #22C55E.
static const char *kStyle = R"(
QMainWindow, QWidget#root { background: #070B24; color: #FFFFFF; }
QWidget#topbar { background: #1A5BFF; }
QLabel { color: #FFFFFF; }
QLabel#brand { font-size: 18px; font-weight: 700; color: #FFFFFF; }
QLabel#live { background: #FF3D57; color: #FFFFFF; border-radius: 10px; padding: 3px 12px; font-weight: 700; }
QLabel#stats { background: #0D1846; border-radius: 12px; padding: 10px 14px; font-family: monospace; font-size: 13px; line-height: 150%; }
QSpinBox { background: #0D1846; color: #FFFFFF; border: 1px solid #7EA6FF; border-radius: 8px; padding: 4px 8px; }
)";

MainWindow::MainWindow(Engine *engine, QWidget *parent) : QMainWindow(parent), m_engine(engine)
{
	setWindowTitle("StudioSpace · Régie (prototype 1)");
	setStyleSheet(kStyle);
	resize(1440, 900);

	auto *root = new QWidget;
	root->setObjectName("root");
	auto *v = new QVBoxLayout(root);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);

	auto *top = new QWidget;
	top->setObjectName("topbar");
	auto *th = new QHBoxLayout(top);
	th->setContentsMargins(18, 10, 18, 10);
	auto *brand = new QLabel("studio space · régie");
	brand->setObjectName("brand");
	auto *live = new QLabel("PROTOTYPE 1");
	live->setObjectName("live");
	th->addWidget(brand);
	th->addStretch();
	th->addWidget(new QLabel("Caméras simulées"));
	m_count = new QSpinBox;
	m_count->setRange(0, 32);
	m_count->setValue(engine->sourceCount());
	th->addWidget(m_count);
	th->addSpacing(12);
	th->addWidget(live);
	v->addWidget(top);

	auto *body = new QHBoxLayout;
	body->setContentsMargins(18, 18, 18, 18);
	body->setSpacing(18);
	body->addWidget(new PreviewWidget, 1);
	m_stats = new QLabel;
	m_stats->setObjectName("stats");
	m_stats->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	m_stats->setMinimumWidth(300);
	body->addWidget(m_stats);
	v->addLayout(body, 1);
	setCentralWidget(root);

	connect(m_count, &QSpinBox::valueChanged, this, [this](int n) { m_engine->setSourceCount(n); });
	auto *t = new QTimer(this);
	connect(t, &QTimer::timeout, this, &MainWindow::refresh);
	t->start(1000);
	refresh();
}

void MainWindow::refresh()
{
	const EngineStats s = m_engine->stats();
	const EngineSettings &cfg = m_engine->settings();
	const double budget = 1000.0 / cfg.fps;
	m_stats->setText(QString("Moteur : %1\n"
				 "Format : %2×%3 à %4 i/s\n\n"
				 "Images/s réelles : %5\n"
				 "Temps par image : %6 ms (budget %7 ms)\n"
				 "Images rendues : %8\n"
				 "Images en retard : %9\n"
				 "Images perdues sortie : %10 / %11")
				 .arg(m_engine->graphicsName())
				 .arg(cfg.width).arg(cfg.height).arg(cfg.fps)
				 .arg(s.activeFps, 0, 'f', 1)
				 .arg(s.frameTimeMs, 0, 'f', 2).arg(budget, 0, 'f', 1)
				 .arg(s.renderedFrames).arg(s.laggedFrames)
				 .arg(s.encodeSkipped).arg(s.encodeTotal));
}
