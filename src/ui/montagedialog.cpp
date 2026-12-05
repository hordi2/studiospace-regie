#include "montagedialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include "core/broadcaster.h"
#include "core/montage.h"
#include <QButtonGroup>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
QString hms(qint64 ms, bool tenths = false)
{
	ms = std::max<qint64>(0, ms);
	const qint64 s = ms / 1000;
	QString t = s >= 3600 ? QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'))
			      : QString("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
	if (tenths)
		t += QString(",%1").arg(ms / 100 % 10);
	return t;
}

QLabel *mlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

QPushButton *pill(const QString &text, const char *name = "pill")
{
	auto *b = new QPushButton(text);
	b->setObjectName(name);
	b->setCursor(Qt::PointingHandCursor);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}
} // namespace

// --- Timeline ----------------------------------------------------------------------

MontageTimeline::MontageTimeline(Montage *m, QWidget *parent) : QWidget(parent), m_m(m)
{
	setMinimumHeight(118);
	setCursor(Qt::PointingHandCursor);
	connect(m, &Montage::changed, this, qOverload<>(&QWidget::update));
}

QRectF MontageTimeline::track() const
{
	return QRectF(14, 30, width() - 28, 46);
}

double MontageTimeline::xAt(qint64 ms) const
{
	const QRectF r = track();
	const qint64 d = std::max<qint64>(1, m_m->durationMs());
	return r.left() + r.width() * double(std::clamp<qint64>(ms, 0, d)) / d;
}

qint64 MontageTimeline::msAt(double x) const
{
	const QRectF r = track();
	return qint64(std::clamp((x - r.left()) / r.width(), 0.0, 1.0) * m_m->durationMs());
}

void MontageTimeline::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(theme::NightLight);
	p.drawRoundedRect(rect(), 14, 14);
	const QRectF r = track();
	const qint64 d = m_m->durationMs();
	QFont f = font();
	f.setPixelSize(10);
	p.setFont(f);
	if (d <= 0) {
		p.setPen(theme::Muted);
		p.drawText(rect(), Qt::AlignCenter, T("Ouvrez un enregistrement pour commencer."));
		return;
	}
	// Time ruler.
	const qint64 steps[] = {1000, 5000, 10000, 30000, 60000, 120000, 300000, 600000, 900000, 1800000, 3600000};
	qint64 step = steps[0];
	for (qint64 s : steps) {
		step = s;
		if (r.width() * s / d >= 70)
			break;
	}
	p.setPen(QColor(138, 149, 201, 160));
	for (qint64 t = 0; t <= d; t += step) {
		const double x = xAt(t);
		p.drawLine(QPointF(x, r.top() - 6), QPointF(x, r.top() - 2));
		p.drawText(QRectF(x - 40, 4, 80, 16), Qt::AlignCenter, hms(t));
	}
	// Whole file (outside start/end: dimmed), kept passages, cuts.
	QPainterPath clip;
	clip.addRoundedRect(r, 8, 8);
	p.save();
	p.setClipPath(clip);
	p.fillRect(r, QColor("#050816"));
	for (const Montage::Range &k : m_m->kept())
		p.fillRect(QRectF(xAt(k.a), r.top(), std::max(1.0, xAt(k.b) - xAt(k.a)), r.height()), theme::Blue);
	for (const Montage::Range &c : m_m->cuts()) {
		const QRectF cr(xAt(c.a), r.top(), std::max(2.0, xAt(c.b) - xAt(c.a)), r.height());
		p.fillRect(cr, QColor(255, 61, 87, 70));
		p.setPen(QPen(theme::Red, 2));
		p.drawLine(cr.topLeft(), cr.bottomLeft());
		p.drawLine(cr.topRight(), cr.bottomRight());
		p.setPen(Qt::NoPen);
	}
	// Subtitles: thin sky bars at the bottom of the track.
	for (const Montage::SubLine &s : m_m->subtitles())
		p.fillRect(QRectF(xAt(s.a), r.bottom() - 6, std::max(1.0, xAt(s.b) - xAt(s.a) - 1), 4),
			   QColor(126, 166, 255, 200));
	p.restore();
	// Start / end handles.
	p.setPen(QPen(Qt::white, 2));
	for (qint64 t : {m_m->inMs(), m_m->outMs()}) {
		const double x = xAt(t);
		p.drawLine(QPointF(x, r.top() - 2), QPointF(x, r.bottom() + 2));
	}
	// Markers from the régie, under the track.
	for (const Montage::Marker &m : m_m->markers()) {
		const double x = xAt(m.ms);
		const bool cut = m.kind == "couper";
		p.setPen(Qt::NoPen);
		p.setBrush(cut ? theme::Red : theme::Sky);
		QPolygonF tri;
		tri << QPointF(x, r.bottom() + 4) << QPointF(x - 5, r.bottom() + 12) << QPointF(x + 5, r.bottom() + 12);
		p.drawPolygon(tri);
	}
	// Cut being marked.
	if (m_pending >= 0) {
		p.setPen(QPen(theme::Red, 2, Qt::DashLine));
		const double x = xAt(m_pending);
		p.drawLine(QPointF(x, r.top() - 4), QPointF(x, r.bottom() + 4));
	}
	// Playhead.
	const double x = xAt(m_m->positionMs());
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::white);
	p.drawRect(QRectF(x - 1, r.top() - 8, 2, r.height() + 16));
	QPolygonF head;
	head << QPointF(x - 6, r.top() - 12) << QPointF(x + 6, r.top() - 12) << QPointF(x, r.top() - 5);
	p.drawPolygon(head);
	// Legend.
	p.setPen(theme::Muted);
	p.drawText(QRectF(r.left(), r.bottom() + 16, r.width(), 14), Qt::AlignLeft | Qt::AlignVCenter,
		   T("Bleu : gardé   ·   Rouge : coupé   ·   ▲ repères de la régie   ·   trait clair : sous-titres"));
}

void MontageTimeline::mousePressEvent(QMouseEvent *e)
{
	if (m_m->isOpen())
		m_m->seek(msAt(e->position().x()));
	update();
}

void MontageTimeline::mouseMoveEvent(QMouseEvent *e)
{
	if ((e->buttons() & Qt::LeftButton) && m_m->isOpen())
		m_m->seek(msAt(e->position().x()));
	update();
}

// --- Dialog ------------------------------------------------------------------------

MontageDialog::MontageDialog(Broadcaster *broadcaster, QWidget *parent)
	: QDialog(parent), m_b(broadcaster), m_m(new Montage(this))
{
	setWindowTitle(T("Studio de montage"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#time { font-family: "Sora"; font-size: 18px; font-weight: 600; }
QLabel#kept { color: #7EA6FF; font-weight: 700; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#screen { background: #000; border-radius: 14px; }
QPushButton#pill { background: #142060; border: none; border-radius: 15px; padding: 7px 14px; color: #fff; font-weight: 600; }
QPushButton#pill:hover { background: #1A2A7A; }
QPushButton#pill:checked { background: #1A5BFF; }
QPushButton#pill:disabled { color: #4A5590; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 16px; padding: 8px 20px; font-weight: 700; color: #fff; }
QPushButton#pillPrimary:disabled { background: #142060; color: #4A5590; }
QPushButton#pillCut { background: #FF3D57; border: none; border-radius: 15px; padding: 7px 14px; color: #fff; font-weight: 700; }
QPushButton#playBtn { background: #1A5BFF; border: none; border-radius: 22px; min-width: 44px; min-height: 44px; font-size: 18px; color: #fff; }
QComboBox { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 6px 12px; color: #fff; }
QComboBox QAbstractItemView { background: #0D1846; color: #fff; selection-background-color: #1A5BFF; }
QTabWidget::pane { border: none; background: #0D1846; border-radius: 16px; }
QTabBar::tab { background: transparent; color: #8A95C9; padding: 8px 16px; font-weight: 600; }
QTabBar::tab:selected { color: #fff; border-bottom: 2px solid #1A5BFF; }
QSlider::groove:horizontal { height: 4px; background: #142060; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #1A5BFF; border-radius: 2px; }
QSlider::handle:horizontal { background: #fff; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QListWidget { background: #070B24; border: none; border-radius: 10px; color: #fff; padding: 4px; }
QListWidget::item { padding: 6px; border-radius: 6px; }
QListWidget::item:selected { background: #1A5BFF; }
QProgressBar { background: #142060; border: none; border-radius: 5px; max-height: 10px; color: transparent; }
QProgressBar::chunk { background: #22C55E; border-radius: 5px; }
QMessageBox { background: #0D1846; }
QMessageBox QLabel { color: #fff; }
QMessageBox QPushButton { background: #1A5BFF; color: #fff; border: none; border-radius: 12px; padding: 7px 16px; font-weight: 700; min-width: 70px; }
)");
	resize(1280, 820);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(12);

	auto *head = new QHBoxLayout;
	head->addWidget(mlbl(T("Studio de <b>montage</b>"), "h1"));
	head->addSpacing(18);
	m_library = new QComboBox;
	m_library->setMinimumWidth(380);
	head->addWidget(m_library, 1);
	auto *open = pill(T("Ouvrir un fichier…"));
	connect(open, &QPushButton::clicked, this, &MontageDialog::browse);
	head->addWidget(open);
	root->addLayout(head);

	auto *body = new QHBoxLayout;
	body->setSpacing(14);
	auto *left = new QVBoxLayout;
	left->setSpacing(10);
	auto *screen = new QFrame;
	screen->setObjectName("screen");
	auto *sl = new QGridLayout(screen);
	sl->setContentsMargins(0, 0, 0, 0);
	m_view = new SourceDisplay;
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	m_view->setBaseSize(ovi.base_width, ovi.base_height);
	sl->addWidget(m_view, 0, 0);
	m_empty = mlbl(T("Choisissez un enregistrement en haut, ou ouvrez un fichier vidéo."), "muted");
	m_empty->setAlignment(Qt::AlignCenter);
	sl->addWidget(m_empty, 0, 0);
	left->addWidget(screen, 1);

	auto *transport = new QHBoxLayout;
	transport->setSpacing(8);
	auto *back = pill(T("−5 s"));
	connect(back, &QPushButton::clicked, this, [this] { m_m->seek(m_m->positionMs() - 5000); });
	m_play = pill("▶", "playBtn");
	connect(m_play, &QPushButton::clicked, this, [this] { m_m->playing() ? m_m->pause() : m_m->play(); });
	auto *fwd = pill(T("+5 s"));
	connect(fwd, &QPushButton::clicked, this, [this] { m_m->seek(m_m->positionMs() + 5000); });
	transport->addWidget(back);
	transport->addWidget(m_play);
	transport->addWidget(fwd);
	m_time = mlbl("00:00 / 00:00", "time");
	transport->addSpacing(10);
	transport->addWidget(m_time);
	transport->addStretch();
	auto *setIn = pill(T("[ Début ici"));
	setIn->setToolTip(T("Tout ce qui est avant est enlevé (touche Q)."));
	connect(setIn, &QPushButton::clicked, this, [this] { m_m->setIn(m_m->positionMs()); });
	auto *setOut = pill(T("Fin ici ]"));
	setOut->setToolTip(T("Tout ce qui est après est enlevé (touche W)."));
	connect(setOut, &QPushButton::clicked, this, [this] { m_m->setOut(m_m->positionMs()); });
	m_cutBtn = pill(T("✂ Couper à partir d'ici"), "pillCut");
	m_cutBtn->setToolTip(T("Un premier appui marque le début du passage à enlever, un second sa fin (touche X)."));
	connect(m_cutBtn, &QPushButton::clicked, this, &MontageDialog::markCut);
	transport->addWidget(setIn);
	transport->addWidget(setOut);
	transport->addWidget(m_cutBtn);
	m_locked = {back, m_play, fwd, setIn, setOut, m_cutBtn, m_library, open};
	left->addLayout(transport);

	m_line = new MontageTimeline(m_m);
	left->addWidget(m_line);
	m_locked << m_line;
	body->addLayout(left, 1);

	auto *tabs = new QTabWidget;
	tabs->setFixedWidth(360);
	tabs->addTab(colourTab(), T("Couleur"));
	tabs->addTab(maskTab(), T("Masque"));
	tabs->addTab(cutsTab(), T("Coupes et repères"));
	body->addWidget(tabs);
	root->addLayout(body, 1);

	auto *foot = new QFrame;
	foot->setObjectName("card");
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(16, 10, 16, 10);
	fl->setSpacing(12);
	m_kept = mlbl("", "kept");
	fl->addWidget(m_kept);
	fl->addStretch();
	m_progress = new QProgressBar;
	m_progress->setRange(0, 1000);
	m_progress->setFixedWidth(200);
	m_progress->hide();
	fl->addWidget(m_progress);
	m_exportInfo = mlbl("", "muted");
	fl->addWidget(m_exportInfo);
	m_exportKind = new QComboBox;
	m_exportKind->addItem(T("Rapide · coupes seulement, sans perte"));
	m_exportKind->addItem(T("Avec couleur et masque · temps réel"));
	fl->addWidget(m_exportKind);
	m_cancel = pill(T("Annuler"));
	m_cancel->hide();
	connect(m_cancel, &QPushButton::clicked, m_m, &Montage::cancelExport);
	fl->addWidget(m_cancel);
	m_export = pill(T("Exporter"), "pillPrimary");
	connect(m_export, &QPushButton::clicked, this, &MontageDialog::startExport);
	fl->addWidget(m_export);
	auto *close = pill(T("Fermer"));
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	fl->addWidget(close);
	root->addWidget(foot);

	connect(m_m, &Montage::changed, this, &MontageDialog::syncFromModel);
	connect(m_m, &Montage::opened, this, [this] {
		m_view->setSource(m_m->picture());
		m_empty->hide();
		syncFromModel();
	});
	connect(m_m, &Montage::exportProgress, this, [this](double f) {
		m_progress->setValue(int(f * 1000));
		m_exportInfo->setText(QString("%1 %").arg(int(f * 100)));
	});
	connect(m_m, &Montage::exportFinished, this, [this](bool ok, const QString &what) {
		m_progress->hide();
		m_cancel->hide();
		m_export->setEnabled(true);
		m_exportInfo->clear();
		if (!ok) {
			QMessageBox::warning(this, T("Export"), what);
			return;
		}
		QMessageBox box(QMessageBox::Information, T("Export terminé"),
				QString(T("La vidéo est prête :\n%1")).arg(QFileInfo(what).fileName()), QMessageBox::NoButton, this);
		QPushButton *show = box.addButton(T("Ouvrir le dossier"), QMessageBox::ActionRole);
		box.addButton(T("OK"), QMessageBox::AcceptRole);
		box.exec();
		if (box.clickedButton() == show)
			QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(what).absolutePath()));
		refreshLibrary();
	});
	connect(m_library, &QComboBox::activated, this, [this](int i) {
		const QString f = m_library->itemData(i).toString();
		if (!f.isEmpty() && f != m_m->file())
			openFile(f);
	});

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &MontageDialog::tick);
	timer->start(100);
	refreshLibrary();
	syncFromModel();
	// Open the newest recording right away (unless one is being written).
	for (int i = 0; i < m_library->count(); ++i) {
		const QString f = m_library->itemData(i).toString();
		if (f.isEmpty() || (m_b && m_b->recording() && f == m_b->lastRecording()) ||
		    QFileInfo(f).completeBaseName().endsWith(QString(T(" - montage.")).chopped(1)))
			continue; // the recording being written, or an export already made
		m_library->setCurrentIndex(i);
		openFile(f);
		break;
	}
}

MontageDialog::~MontageDialog()
{
	m_view->setSource(nullptr);
	m_m->cancelExport();
}

QWidget *MontageDialog::colourTab()
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(mlbl(T("LOOKS"), "eyebrow"));
	m_looks = new QButtonGroup(this);
	m_looks->setExclusive(true);
	auto *grid = new QGridLayout;
	grid->setSpacing(6);
	QStringList looks{T("Aucun")};
	looks << Montage::builtInLooks();
	for (int i = 0; i < looks.size(); ++i) {
		auto *b = pill(looks[i]);
		b->setCheckable(true);
		m_looks->addButton(b, i);
		grid->addWidget(b, i / 3, i % 3);
	}
	v->addLayout(grid);
	connect(m_looks, &QButtonGroup::idClicked, this, [this](int id) {
		if (m_syncing || !m_m->isOpen())
			return;
		Montage::Grade g = m_m->grade();
		g.lut = id == 0 ? QString() : Montage::lookFile(Montage::builtInLooks().value(id - 1));
		m_m->setGrade(g);
	});
	auto *lutRow = new QHBoxLayout;
	auto *lutFile = pill(T("Fichier LUT…"));
	lutFile->setToolTip(T("Un look .cube ou .png fait dans DaVinci Resolve, Premiere ou Lightroom."));
	connect(lutFile, &QPushButton::clicked, this, [this] {
		const QString f = QFileDialog::getOpenFileName(this, T("Choisir un LUT"), QString(),
							       T("Looks (*.cube *.png)"));
		if (f.isEmpty() || !m_m->isOpen())
			return;
		Montage::Grade g = m_m->grade();
		g.lut = f;
		m_m->setGrade(g);
	});
	lutRow->addWidget(lutFile);
	m_lutName = mlbl("", "muted");
	lutRow->addWidget(m_lutName, 1);
	v->addLayout(lutRow);
	v->addWidget(mlbl(T("Intensité du look"), "muted"));
	m_lutAmount = new QSlider(Qt::Horizontal);
	m_lutAmount->setRange(0, 100);
	connect(m_lutAmount, &QSlider::valueChanged, this, &MontageDialog::pushGrade);
	v->addWidget(m_lutAmount);

	v->addSpacing(6);
	v->addWidget(mlbl(T("RÉGLAGES"), "eyebrow"));
	const QString names[6] = {T("Lumière"), T("Contraste"), T("Saturation"), T("Gamma"), T("Teinte"), T("Température")};
	for (int i = 0; i < 6; ++i) {
		auto *row = new QHBoxLayout;
		auto *n = mlbl(names[i], "");
		n->setFixedWidth(92);
		row->addWidget(n);
		m_sl[i] = new QSlider(Qt::Horizontal);
		m_sl[i]->setRange(i == 4 ? -180 : -100, i == 4 ? 180 : 100);
		connect(m_sl[i], &QSlider::valueChanged, this, &MontageDialog::pushGrade);
		row->addWidget(m_sl[i], 1);
		v->addLayout(row);
	}
	auto *reset = pill(T("Tout remettre à zéro"));
	connect(reset, &QPushButton::clicked, this, [this] {
		if (!m_m->isOpen())
			return;
		Montage::Grade g = m_m->grade();
		const QString mask = g.mask;
		const double soft = g.maskSoftness;
		g = Montage::Grade();
		g.mask = mask;
		g.maskSoftness = soft;
		m_m->setGrade(g);
	});
	v->addWidget(reset, 0, Qt::AlignLeft);
	v->addStretch();
	return w;
}

QWidget *MontageDialog::maskTab()
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(mlbl(T("FORME"), "eyebrow"));
	m_masks = new QButtonGroup(this);
	const QStringList labels{T("Aucun"), T("Vignette"), T("Cercle"), T("Cinéma")};
	auto *grid = new QGridLayout;
	grid->setSpacing(6);
	for (int i = 0; i < labels.size(); ++i) {
		auto *b = pill(labels[i]);
		b->setCheckable(true);
		m_masks->addButton(b, i);
		grid->addWidget(b, i / 2, i % 2);
	}
	v->addLayout(grid);
	auto *help = mlbl(T("Vignette : bords assombris en douceur. Cercle : l'image dans un rond. "
			    "Cinéma : bandes noires en haut et en bas, comme au cinéma."),
			  "muted");
	help->setWordWrap(true);
	v->addWidget(help);
	connect(m_masks, &QButtonGroup::idClicked, this, [this](int id) {
		if (m_syncing || !m_m->isOpen())
			return;
		static const char *kinds[] = {"", "vignette", "cercle", "cinema"};
		Montage::Grade g = m_m->grade();
		g.mask = kinds[id];
		m_m->setGrade(g);
	});
	v->addSpacing(6);
	v->addWidget(mlbl(T("Douceur du bord"), "muted"));
	m_soft = new QSlider(Qt::Horizontal);
	m_soft->setRange(0, 100);
	connect(m_soft, &QSlider::valueChanged, this, &MontageDialog::pushGrade);
	v->addWidget(m_soft);
	v->addStretch();
	return w;
}

QWidget *MontageDialog::cutsTab()
{
	auto *w = new QWidget;
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(mlbl(T("PASSAGES ENLEVÉS"), "eyebrow"));
	m_cuts = new QListWidget;
	m_cuts->setToolTip(T("Cliquer : aller au passage. Double-clic : le remettre."));
	connect(m_cuts, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
		const int i = m_cuts->row(it);
		if (i >= 0 && i < m_m->cuts().size())
			m_m->seek(m_m->cuts()[i].a);
	});
	connect(m_cuts, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { m_m->removeCut(m_cuts->row(it)); });
	v->addWidget(m_cuts, 1);
	auto *remove = pill(T("Remettre le passage choisi"));
	connect(remove, &QPushButton::clicked, this, [this] {
		if (m_cuts->currentRow() >= 0)
			m_m->removeCut(m_cuts->currentRow());
	});
	v->addWidget(remove, 0, Qt::AlignLeft);
	v->addSpacing(6);
	v->addWidget(mlbl(T("REPÈRES DE LA RÉGIE"), "eyebrow"));
	m_markers = new QListWidget;
	m_markers->setWordWrap(true);
	connect(m_markers, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
		m_m->seek(it->data(Qt::UserRole).toLongLong());
	});
	v->addWidget(m_markers, 1);
	m_import = pill(T("✂ Enlever les passages marqués"));
	m_import->setToolTip(T("Chaque paire de ✂ posée pendant le direct (touche X) devient un passage enlevé."));
	connect(m_import, &QPushButton::clicked, this, [this] {
		const int n = m_m->importCutMarkers();
		m_exportInfo->setText(n ? QString(T("%1 passage(s) enlevé(s)")).arg(n) : T("Aucun ✂ dans ce fichier"));
	});
	v->addWidget(m_import, 0, Qt::AlignLeft);
	return w;
}

void MontageDialog::refreshLibrary()
{
	const QString cur = m_m->file();
	m_library->clear();
	const QStringList files = Montage::recentFiles(m_b ? m_b->recordFolder() : QString());
	if (files.isEmpty())
		m_library->addItem(T("Aucun enregistrement pour l'instant"), QString());
	for (const QString &f : files) {
		const QFileInfo fi(f);
		m_library->addItem(QString("%1   ·   %2").arg(fi.fileName(), fi.lastModified().toString("dd/MM HH:mm")), f);
	}
	if (!cur.isEmpty() && m_library->findData(cur) < 0)
		m_library->insertItem(0, QFileInfo(cur).fileName(), cur);
	if (!cur.isEmpty())
		m_library->setCurrentIndex(m_library->findData(cur));
}

void MontageDialog::browse()
{
	const QString f = QFileDialog::getOpenFileName(this, T("Ouvrir une vidéo"), m_b ? m_b->recordFolder() : QString(),
						       T("Vidéos (*.mkv *.mp4 *.mov *.m4v *.webm)"));
	if (!f.isEmpty()) {
		openFile(f);
		refreshLibrary();
	}
}

void MontageDialog::openFile(const QString &file)
{
	if (m_m->exporting())
		return;
	m_view->setSource(nullptr);
	m_cutStart = -1;
	m_line->setPendingCut(-1);
	if (!m_m->open(file)) {
		m_empty->show();
		QMessageBox::warning(this, T("Studio de montage"), T("Ce fichier ne peut pas être ouvert."));
	}
}

void MontageDialog::tick()
{
	if (!m_m->isOpen()) {
		m_time->setText("00:00 / 00:00");
		return;
	}
	m_time->setText(QString("%1 / %2").arg(hms(m_m->positionMs(), true), hms(m_m->durationMs())));
	m_play->setText(m_m->playing() ? "❚❚" : "▶");
	for (QWidget *w : m_locked)
		w->setEnabled(!m_m->exporting());
	m_line->update();
	if (!m_m->exporting()) {
		const bool busy = m_b && (m_b->recording() || m_b->streaming());
		m_exportKind->setItemData(1, busy ? T("Pendant un direct ou un enregistrement, seul l'export rapide est possible.")
						  : QString(),
					  Qt::ToolTipRole);
		if (busy && m_exportKind->currentIndex() == 1)
			m_exportKind->setCurrentIndex(0);
	}
}

void MontageDialog::syncFromModel()
{
	m_syncing = true;
	const Montage::Grade &g = m_m->grade();
	const double vals[6] = {g.light, g.contrast, g.saturation, g.gamma, g.hue / 180.0, g.temperature};
	for (int i = 0; i < 6; ++i)
		m_sl[i]->setValue(int(std::round(vals[i] * (i == 4 ? 180 : 100))));
	m_lutAmount->setValue(int(std::round(g.lutAmount * 100)));
	m_lutAmount->setEnabled(!g.lut.isEmpty());
	int look = g.lut.isEmpty() ? 0 : -1;
	const QStringList looks = Montage::builtInLooks();
	for (int i = 0; i < looks.size() && look < 0; ++i)
		if (QFileInfo(Montage::lookFile(looks[i])).fileName() == QFileInfo(g.lut).fileName())
			look = i + 1;
	for (QAbstractButton *b : m_looks->buttons())
		b->setChecked(m_looks->id(b) == look);
	m_lutName->setText(look < 0 ? QFileInfo(g.lut).fileName() : QString());
	static const QStringList kinds{"", "vignette", "cercle", "cinema"};
	const int mk = std::max(0, int(kinds.indexOf(g.mask)));
	if (QAbstractButton *b = m_masks->button(mk))
		b->setChecked(true);
	m_soft->setValue(int(std::round(g.maskSoftness * 100)));
	m_soft->setEnabled(!g.mask.isEmpty());

	m_cuts->clear();
	for (const Montage::Range &c : m_m->cuts())
		m_cuts->addItem(QString("✂  %1  →  %2   (%3 s)").arg(hms(c.a), hms(c.b)).arg((c.b - c.a + 500) / 1000));
	m_markers->clear();
	int cutMarks = 0;
	for (const Montage::Marker &mk2 : m_m->markers()) {
		const bool cut = mk2.kind == "couper";
		cutMarks += cut;
		auto *it = new QListWidgetItem(QString("%1  %2   %3").arg(cut ? "✂" : "★", hms(mk2.ms), mk2.shot));
		it->setData(Qt::UserRole, mk2.ms);
		m_markers->addItem(it);
	}
	if (m_m->markers().isEmpty())
		m_markers->addItem(T("Aucun repère : pendant le direct, M marque un moment fort et X un passage à couper."));
	m_import->setEnabled(cutMarks > 0);

	if (m_m->isOpen()) {
		const qint64 total = m_m->durationMs(), kept = m_m->keptMs();
		m_kept->setText(QString(T("Durée gardée : %1 sur %2")).arg(hms(kept), hms(total)) +
				(total > kept ? QString(T("   ·   %1 enlevé")).arg(hms(total - kept)) : QString()));
	} else {
		m_kept->setText(T("Aucun fichier ouvert"));
	}
	m_export->setEnabled(m_m->isOpen() && !m_m->exporting());
	m_syncing = false;
	m_line->update();
}

void MontageDialog::pushGrade()
{
	if (m_syncing || !m_m->isOpen())
		return;
	Montage::Grade g = m_m->grade();
	g.light = m_sl[0]->value() / 100.0;
	g.contrast = m_sl[1]->value() / 100.0;
	g.saturation = m_sl[2]->value() / 100.0;
	g.gamma = m_sl[3]->value() / 100.0;
	g.hue = m_sl[4]->value();
	g.temperature = m_sl[5]->value() / 100.0;
	g.lutAmount = m_lutAmount->value() / 100.0;
	g.maskSoftness = m_soft->value() / 100.0;
	m_m->setGrade(g);
}

void MontageDialog::markCut()
{
	if (!m_m->isOpen())
		return;
	const qint64 now = m_m->positionMs();
	if (m_cutStart < 0) {
		m_cutStart = now;
		m_cutBtn->setText(T("✂ Fin du passage à enlever"));
		m_line->setPendingCut(now);
		return;
	}
	m_m->addCut(std::min(m_cutStart, now), std::max(m_cutStart, now));
	m_cutStart = -1;
	m_line->setPendingCut(-1);
	m_cutBtn->setText(T("✂ Couper à partir d'ici"));
}

void MontageDialog::startExport()
{
	if (!m_m->isOpen() || m_m->exporting())
		return;
	const bool render = m_exportKind->currentIndex() == 1;
	if (render && m_b && (m_b->recording() || m_b->streaming())) {
		QMessageBox::information(this, T("Export"),
					 T("Pendant un direct ou un enregistrement, seul l'export rapide est possible."));
		return;
	}
	const QFileInfo fi(m_m->file());
	const QString ext = render ? "mp4" : fi.suffix().toLower();
	const QString suggested = fi.absolutePath() + "/" + fi.completeBaseName() + T(" - montage.") + ext;
	const QString path = QFileDialog::getSaveFileName(this, T("Enregistrer la vidéo montée"), suggested,
							  QString("%1 (*.%2)").arg(T("Vidéo"), ext));
	if (path.isEmpty())
		return;
	if (QFileInfo(path).absoluteFilePath() == fi.absoluteFilePath()) {
		QMessageBox::warning(this, T("Export"), T("Choisissez un autre nom que l'original."));
		return;
	}
	QString err;
	const bool ok = render ? m_m->exportRender(path, &err) : m_m->exportFast(path, &err);
	if (!ok) {
		QMessageBox::warning(this, T("Export"), err);
		return;
	}
	m_export->setEnabled(false);
	m_progress->setValue(0);
	m_progress->show();
	m_cancel->show();
	m_exportInfo->setText(render ? T("Rendu en cours…") : T("Copie en cours…"));
}

void MontageDialog::keyPressEvent(QKeyEvent *e)
{
	if (m_m->exporting() && e->key() != Qt::Key_Escape)
		return;
	switch (e->key()) {
	case Qt::Key_Space:
		m_m->playing() ? m_m->pause() : m_m->play();
		break;
	case Qt::Key_Left:
		m_m->seek(m_m->positionMs() - (e->modifiers() & Qt::ShiftModifier ? 1000 : 5000));
		break;
	case Qt::Key_Right:
		m_m->seek(m_m->positionMs() + (e->modifiers() & Qt::ShiftModifier ? 1000 : 5000));
		break;
	case Qt::Key_X:
		markCut();
		break;
	case Qt::Key_Q:
		m_m->setIn(m_m->positionMs());
		break;
	case Qt::Key_W:
		m_m->setOut(m_m->positionMs());
		break;
	default:
		QDialog::keyPressEvent(e);
	}
}
