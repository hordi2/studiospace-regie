#include "studiomontage.h"
#include "core/edit/editbridge.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMenu>
#include <QCoreApplication>
#include "../core/edit/edittrack.h"
#include <QProgressDialog>
#include <QTabBar>
#include "colorwheel.h"
#include "i18n.h"
#include "theme.h"
#include "core/appsettings.h"
#include "core/cinelut.h"
#include "core/montage.h"
#include "core/edit/editexport.h"
#include "core/transcriber.h"
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include "core/edit/editrender.h"
#include "core/edit/mediareader.h"
#include <QToolButton>
#include "miniaudio.h"
#include <obs.h>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QLinearGradient>
#include <functional>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <thread>

using namespace edit;

namespace {

QString tc(qint64 ms, double fps)
{
	ms = std::max<qint64>(0, ms);
	const qint64 s = ms / 1000;
	const int f = int((ms % 1000) * fps / 1000);
	return QString("%1:%2:%3:%4")
		.arg(s / 3600, 2, 10, QChar('0'))
		.arg(s / 60 % 60, 2, 10, QChar('0'))
		.arg(s % 60, 2, 10, QChar('0'))
		.arg(f, 2, 10, QChar('0'));
}

QPushButton *pill(const QString &text, const char *name = "pill")
{
	auto *b = new QPushButton(text);
	b->setObjectName(name);
	b->setCursor(Qt::PointingHandCursor);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

QLabel *section(const QString &text)
{
	auto *l = new QLabel(text);
	l->setStyleSheet("font-family: 'Sora'; font-weight: 600; font-size: 13px; color: #7EA6FF; margin-top: 8px;");
	return l;
}

QLabel *hint(const QString &text)
{
	auto *l = new QLabel(text);
	l->setWordWrap(true);
	l->setStyleSheet("color: #8A95C9; font-size: 12px;");
	return l;
}

QSlider *slider(int min, int max, int value = 0)
{
	auto *s = new QSlider(Qt::Horizontal);
	s->setRange(min, max);
	s->setValue(value);
	s->setFocusPolicy(Qt::NoFocus);
	return s;
}

QDoubleSpinBox *spin(double min, double max, double step, int decimals, const QString &suffix = QString())
{
	auto *s = new QDoubleSpinBox;
	s->setRange(min, max);
	s->setSingleStep(step);
	s->setDecimals(decimals);
	s->setSuffix(suffix);
	s->setKeyboardTracking(false);
	return s;
}

QWidget *scrollWrap(QWidget *inner)
{
	auto *sa = new QScrollArea;
	// Panels have a fixed width: let the content follow it instead of overflowing.
	if (inner->layout())
		inner->layout()->setSizeConstraint(QLayout::SetNoConstraint);
	inner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	sa->setWidget(inner);
	sa->setWidgetResizable(true);
	sa->setFrameShape(QFrame::NoFrame);
	sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	sa->setStyleSheet("QScrollArea { background: transparent; } QScrollArea > QWidget > QWidget { background: transparent; }");
	return sa;
}

QString projectsFolder()
{
	const QString d = appsettings::folder() + "/montages";
	QDir().mkpath(d);
	return d;
}

} // namespace

// --- Sound widgets ---------------------------------------------------------------------------

// A level meter: -60..0 dB, green → yellow → red (meters may use a gradient).
class MeterBar : public QWidget {
	Q_OBJECT // Qt 6.11 findChild<MeterBar*> needs it
public:
	explicit MeterBar(QWidget *parent = nullptr) : QWidget(parent) { setFixedHeight(8); }
	void setLevel(float peak)
	{
		const double db = peak > 1e-6 ? 20 * std::log10(peak) : -90;
		const double v = std::clamp((db + 60) / 60, 0.0, 1.0);
		m_level = v > m_level ? v : std::max(0.0, m_level - 0.04); // falls back gently
		m_hold = std::max(m_hold - 0.005, m_level);
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF r = rect();
		p.setPen(Qt::NoPen);
		p.setBrush(QColor("#0b1030"));
		p.drawRoundedRect(r, 4, 4);
		QLinearGradient g(r.topLeft(), r.topRight());
		g.setColorAt(0, QColor("#17c27a"));
		g.setColorAt(0.75, QColor("#c8e34a"));
		g.setColorAt(0.9, QColor("#ffb020"));
		g.setColorAt(1, QColor("#ff3b5c"));
		p.setBrush(g);
		p.drawRoundedRect(QRectF(r.left(), r.top(), r.width() * m_level, r.height()), 4, 4);
		p.setBrush(QColor("#ffffff"));
		p.drawRect(QRectF(r.left() + r.width() * m_hold - 1, r.top(), 2, r.height()));
	}

private:
	double m_level = 0, m_hold = 0;
};

// EQ, rumble cut, noise reduction and compressor, for a clip or a track.
class FxEditor : public QWidget {
public:
	std::function<void(const AudioFx &)> changed;
	explicit FxEditor(bool withPreset, QWidget *parent = nullptr) : QWidget(parent)
	{
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 0);
		l->setSpacing(4);
		if (withPreset) {
			auto *row = new QHBoxLayout;
			auto *clear = pill(T("Voix claire (conseillé)"));
			auto *zero = pill(T("Remettre à zéro"));
			row->addWidget(clear, 1);
			row->addWidget(zero);
			l->addLayout(row);
			connect(clear, &QPushButton::clicked, this, [this] {
				AudioFx f;
				f.rumble = true;
				f.denoise = 0.5;
				f.comp = 0.5;
				f.low = -2;
				f.mid = 2;
				f.midHz = 3000;
				f.high = 2;
				set(f);
				emitChange();
			});
			connect(zero, &QPushButton::clicked, this, [this] {
				set(AudioFx());
				emitChange();
			});
		}
		auto *f = new QFormLayout;
		f->setHorizontalSpacing(8);
		f->setVerticalSpacing(3);
		auto add = [&](const QString &name, int lo, int hi) {
			QSlider *s = slider(lo, hi, 0);
			f->addRow(name, s);
			connect(s, &QSlider::valueChanged, this, [this] { emitChange(); });
			return s;
		};
		m_denoise = add(T("Débruitage"), 0, 100);
		m_comp = add(T("Compresseur"), 0, 100);
		m_low = add(T("Graves"), -24, 24);
		m_mid = add(T("Médiums"), -24, 24);
		m_high = add(T("Aigus"), -24, 24);
		l->addLayout(f);
		m_rumble = new QCheckBox(T("Couper les basses (vent, clim, table)"));
		l->addWidget(m_rumble);
		connect(m_rumble, &QCheckBox::toggled, this, [this] { emitChange(); });
	}
	void set(const AudioFx &f)
	{
		m_sync = true;
		m_cur = f;
		m_denoise->setValue(int(std::lround(f.denoise * 100)));
		m_comp->setValue(int(std::lround(f.comp * 100)));
		m_low->setValue(int(std::lround(f.low * 2)));
		m_mid->setValue(int(std::lround(f.mid * 2)));
		m_high->setValue(int(std::lround(f.high * 2)));
		m_rumble->setChecked(f.rumble);
		m_sync = false;
	}

private:
	void emitChange()
	{
		if (m_sync)
			return;
		m_cur.denoise = m_denoise->value() / 100.0;
		m_cur.comp = m_comp->value() / 100.0;
		m_cur.low = m_low->value() / 2.0;
		m_cur.mid = m_mid->value() / 2.0;
		m_cur.high = m_high->value() / 2.0;
		m_cur.rumble = m_rumble->isChecked();
		if (changed)
			changed(m_cur);
	}
	AudioFx m_cur;
	bool m_sync = false;
	QSlider *m_denoise, *m_comp, *m_low, *m_mid, *m_high;
	QCheckBox *m_rumble;
};

// One mixer strip: an audio track.
class MixStrip : public QFrame {
public:
	int track = 0;
	QLabel *name = nullptr, *gainLbl = nullptr;
	QComboBox *role = nullptr;
	QPushButton *mute = nullptr, *solo = nullptr, *fxBtn = nullptr;
	MeterBar *meter = nullptr;
	QSlider *gain = nullptr, *pan = nullptr;
	FxEditor *fx = nullptr;
};

// --- Preview sound (miniaudio) -------------------------------------------------------------

struct StudioMontage::AudioOut {
	ma_device device{};
	bool ok = false;
	std::mutex mx;
	Project project;
	AudioMix mix;
	std::atomic<qint64> samples{0}; // played since start
	qint64 startMs = 0;
	std::atomic<bool> playing{false};

	static void callback(ma_device *d, void *out, const void *, ma_uint32 frames)
	{
		auto *self = static_cast<AudioOut *>(d->pUserData);
		float *o = static_cast<float *>(out);
		if (!self->playing) {
			std::fill(o, o + frames * 2, 0.f);
			return;
		}
		std::lock_guard<std::mutex> lock(self->mx);
		const qint64 at = self->startMs + qint64(self->samples * 1000.0 / 48000.0);
		self->mix.mix(self->project, at, int(frames), o);
		self->samples += frames;
	}
	AudioOut()
	{
		ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
		cfg.playback.format = ma_format_f32;
		cfg.playback.channels = 2;
		cfg.sampleRate = 48000;
		cfg.dataCallback = callback;
		cfg.pUserData = this;
		ok = ma_device_init(nullptr, &cfg, &device) == MA_SUCCESS;
	}
	~AudioOut()
	{
		if (ok)
			ma_device_uninit(&device);
	}
	void start(const Project &p, qint64 ms)
	{
		if (!ok)
			return;
		{
			std::lock_guard<std::mutex> lock(mx);
			project = p;
			startMs = ms;
			samples = 0;
		}
		playing = true;
		ma_device_start(&device);
	}
	void stop()
	{
		playing = false;
		if (ok)
			ma_device_stop(&device);
	}
	qint64 positionMs() const { return startMs + qint64(samples * 1000.0 / 48000.0); }
};

// --- Window ----------------------------------------------------------------------------------

StudioMontage::StudioMontage(QWidget *parent, const QString &projectFile) : QDialog(parent)
{
	setWindowTitle(T("StudioSpace · Studio de montage"));
	setWindowFlag(Qt::WindowMaximizeButtonHint);
	resize(1560, 940);
	setStyleSheet(theme::styleSheet() +
		"QDialog { background: #070B24; }"
		"QLabel { color: #C9D3FF; }"
		"QPushButton#pill { background: #142060; border: none; border-radius: 13px; padding: 6px 12px; color: #fff; font-weight: 600; }"
		"QPushButton#pill:hover { background: #1A2A7A; }"
		"QPushButton#pill:checked { background: #1A5BFF; }"
		"QScrollBar:vertical { background: transparent; width: 8px; }"
		"QScrollBar::handle:vertical { background: rgba(126,166,255,0.35); border-radius: 4px; min-height: 30px; }"
		"QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
		"QListWidget { background: #0b1233; border: none; border-radius: 10px; }"
		"QListWidget::item { color: white; border-radius: 6px; padding: 3px; }"
		"QListWidget::item:selected { background: #1A5BFF; }"
		"QComboBox, QDoubleSpinBox, QLineEdit { background: #0D1846; border: 1px solid rgba(126,166,255,0.35); border-radius: 8px; padding: 4px 8px; color: white; }"
		"QComboBox QAbstractItemView { background: #0D1846; color: white; selection-background-color: #1A5BFF; }"
		"QCheckBox { color: white; }"
		"QTabWidget::pane { border: none; }"
		"QTabBar::tab { background: transparent; color: #8A95C9; padding: 6px 10px; font-weight: 600; }"
		"QTabBar::tab:selected { color: white; border-bottom: 2px solid #1A5BFF; }"
		"QProgressBar { background: #0D1846; border: none; border-radius: 6px; height: 12px; text-align: center; color: white; }"
		"QProgressBar::chunk { background: #1A5BFF; border-radius: 6px; }");

	m_clock = new QElapsedTimer;
	m_worker = new ViewerWorker;
	m_worker->moveToThread(&m_thread);
	connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
	m_thread.start();
	m_audio = std::make_unique<AudioOut>();

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(12, 10, 12, 10);
	root->setSpacing(8);
	root->addWidget(buildHeader());

	// Middle: left panel | viewer | right panel.
	auto *mid = new QHBoxLayout;
	mid->setSpacing(10);
	m_left = new QStackedWidget;
	m_left->setFixedWidth(320);
	m_right = new QStackedWidget;
	m_right->setFixedWidth(360);

	auto *centre = new QVBoxLayout;
	m_viewer = new StudioViewer;
	centre->addWidget(m_viewer, 1);
	auto *transport = new QHBoxLayout;
	auto *toStart = pill(QStringLiteral("⏮"));
	auto *back = pill(QStringLiteral("◀︎"));
	m_playBtn = pill(QStringLiteral("▶"));
	m_playBtn->setMinimumWidth(56);
	auto *fwd = pill(QStringLiteral("▶︎▶︎"));
	auto *toEnd = pill(QStringLiteral("⏭"));
	m_time = new QLabel;
	m_time->setStyleSheet("font-family: 'Sora'; font-size: 16px; font-weight: 600; color: white;");
	transport->addStretch();
	for (QWidget *w : {static_cast<QWidget *>(toStart), static_cast<QWidget *>(back), static_cast<QWidget *>(m_playBtn),
			   static_cast<QWidget *>(fwd), static_cast<QWidget *>(toEnd)})
		transport->addWidget(w);
	transport->addSpacing(16);
	transport->addWidget(m_time);
	transport->addStretch();
	centre->addLayout(transport);
	connect(toStart, &QPushButton::clicked, this, [this] { setPlayhead(0); });
	connect(toEnd, &QPushButton::clicked, this, [this] { setPlayhead(m_p.duration()); });
	connect(back, &QPushButton::clicked, this, [this] { setPlayhead(m_ms - qint64(1000 / m_p.fps)); });
	connect(fwd, &QPushButton::clicked, this, [this] { setPlayhead(m_ms + qint64(1000 / m_p.fps)); });
	connect(m_playBtn, &QPushButton::clicked, this, &StudioMontage::togglePlay);
	connect(m_viewer, &StudioViewer::wheelTime, this, [this](int f) { setPlayhead(m_ms + qint64(f * 1000 / m_p.fps)); });
	connect(m_viewer, &StudioViewer::windowMoved, this, [this] {
		if (Clip *c = sel()) {
			if (!c->window.track.isEmpty()) {
				// A tracked shape: the whole path moves with it, size and angle follow.
				const Window before = c->window.at(m_ms - c->start);
				const double dx = m_winView.cx - before.cx, dy = m_winView.cy - before.cy;
				for (Window::TrackPoint &tp : c->window.track)
					tp.cx += dx, tp.cy += dy;
				c->window.cx += dx;
				c->window.cy += dy;
				c->window.w = m_winView.w;
				c->window.h = m_winView.h;
				c->window.angle = m_winView.angle;
			}
			m_dirty = true;
			refreshColor();
			requestFrame();
		}
	});

	mid->addWidget(m_left);
	mid->addLayout(centre, 1);
	mid->addWidget(m_right);
	root->addLayout(mid, 3);

	// Timeline with its tools.
	m_timelineBox = new QWidget;
	auto *tl = new QVBoxLayout(m_timelineBox);
	tl->setContentsMargins(0, 0, 0, 0);
	tl->setSpacing(4);
	// Timelines of the project (tabs, as in DaVinci) and tracks.
	auto *tlRow = new QHBoxLayout;
	tlRow->setSpacing(6);
	m_tlTabs = new QTabBar;
	m_tlTabs->setDrawBase(false);
	m_tlTabs->setExpanding(false);
	m_tlTabs->setStyleSheet("QTabBar::tab { background: #0D1846; color: #B9C3EE; padding: 4px 14px; border-radius: 10px; margin-right: 4px; }"
				"QTabBar::tab:selected { background: #1A5BFF; color: white; }");
	auto *tlBtn = pill(T("Timelines ▾"));
	auto *trBtn = pill(T("Pistes ▾"));
	tlBtn->setToolTip(T("Plusieurs timelines dans le projet (version longue, version 9:16, teaser…) et imbrication : un passage devient un seul clip."));
	trBtn->setToolTip(T("Autant de pistes vidéo et son que tu veux."));
	auto *tlLabel = new QLabel(T("Timeline"));
	tlLabel->setStyleSheet("color: #8A95C9;");
	tlRow->addWidget(tlLabel);
	tlRow->addWidget(m_tlTabs);
	tlRow->addStretch();
	tlRow->addWidget(tlBtn);
	tlRow->addWidget(trBtn);
	tl->addLayout(tlRow);
	connect(m_tlTabs, &QTabBar::tabBarClicked, this, [this](int i) {
		if (i >= 0)
			openTimeline(m_tlTabs->tabData(i).toString());
	});
	connect(tlBtn, &QPushButton::clicked, this, [this, tlBtn] { timelineMenu(tlBtn); });
	connect(trBtn, &QPushButton::clicked, this, [this, trBtn] { tracksMenu(trBtn); });

	auto *tools = new QHBoxLayout;
	auto *selectBtn = pill(T("Sélection (A)"));
	m_bladeBtn = pill(T("Lame (B)"));
	selectBtn->setCheckable(true);
	m_bladeBtn->setCheckable(true);
	selectBtn->setChecked(true);
	auto *trimBtn = pill(T("Trim (T)"));
	trimBtn->setCheckable(true);
	trimBtn->setToolTip(T("Glisse un bord : le clip raccourcit ou s'allonge et la suite suit (ripple). Alt + bord : déplace la coupe entre deux clips (roll). "
			      "Glisse un clip : autre moment du même plan (slip). Alt + clip : le clip glisse entre ses voisins (slide)."));
	auto *magnetBtn = pill(T("Magnétisme (N)"));
	magnetBtn->setCheckable(true);
	magnetBtn->setChecked(true);
	magnetBtn->setToolTip(T("Les clips s'accrochent aux bords, aux repères, à la tête de lecture et aux marques In / Out."));
	auto *insertBtn = pill(T("Insérer (F9)"));
	auto *overBtn = pill(T("Écraser (F10)"));
	insertBtn->setToolTip(T("Montage 3 points : I et O marquent l'entrée et la sortie sur la timeline, puis le média choisi dans les médias se place là. Insérer pousse la suite."));
	overBtn->setToolTip(T("Montage 3 points : le média choisi remplace ce qui est entre I et O (ou depuis la tête de lecture)."));
	auto *toolGroup = new QButtonGroup(this);
	toolGroup->addButton(selectBtn);
	toolGroup->addButton(m_bladeBtn);
	toolGroup->addButton(trimBtn);
	m_trimBtn = trimBtn;
	m_magnetBtn = magnetBtn;
	connect(trimBtn, &QPushButton::clicked, this, [this] { m_timeline->setTrim(true); });
	connect(magnetBtn, &QPushButton::toggled, this, [this](bool on) { m_timeline->setMagnet(on); });
	connect(insertBtn, &QPushButton::clicked, this, [this] { threePoint(true); });
	connect(overBtn, &QPushButton::clicked, this, [this] { threePoint(false); });
	auto *cutHere = pill(T("Couper au curseur (Ctrl+B)"));
	auto *del = pill(T("Supprimer"));
	auto *ripple = pill(T("Supprimer et raccorder"));
	auto *undoBtn = pill(QStringLiteral("↶"));
	auto *redoBtn = pill(QStringLiteral("↷"));
	auto *zin = pill(QStringLiteral("＋"));
	auto *zout = pill(QStringLiteral("－"));
	m_status = new QLabel;
	m_status->setStyleSheet("color: #8A95C9;");
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // a long message never widens the window
	m_status->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	auto *marks = pill(T("Repères ▾"));
	marks->setToolTip(T("Les repères posés pendant le direct : moments forts, passages à couper, chapitres."));
	for (QPushButton *b : {selectBtn, m_bladeBtn, trimBtn, magnetBtn, cutHere, del, ripple, insertBtn, overBtn, undoBtn, redoBtn, marks})
		tools->addWidget(b);
	connect(marks, &QPushButton::clicked, this, [this, marks] {
		QMenu menu(this);
		int cuts = 0, chapters = 0;
		for (const Repere &r : std::as_const(m_p.reperes)) {
			cuts += r.kind == "couper";
			chapters += r.kind == "chapitre";
		}
		QAction *next = menu.addAction(T("Aller au repère suivant"));
		next->setEnabled(!m_p.reperes.isEmpty());
		QAction *rm = menu.addAction(QString(T("Retirer les passages à couper (%1)")).arg((cuts + 1) / 2));
		rm->setEnabled(cuts > 0);
		QAction *yt = menu.addAction(QString(T("Copier les chapitres YouTube (%1)")).arg(chapters));
		QAction *addCh = menu.addAction(T("Poser un chapitre au curseur"));
		QAction *got = menu.exec(marks->mapToGlobal(QPoint(0, marks->height())));
		if (got == next) {
			for (const Repere &r : std::as_const(m_p.reperes))
				if (r.ms > m_ms + 40) {
					setPlayhead(r.ms);
					m_timeline->ensureVisible(r.ms);
					return;
				}
			setPlayhead(m_p.reperes.first().ms);
		} else if (got == rm) {
			snapshot();
			const int n = edit::removeCutPassages(m_p);
			changed();
			m_status->setText(QString(T("%1 passage(s) retiré(s), le film est raccordé.")).arg(n));
		} else if (got == yt) {
			QGuiApplication::clipboard()->setText(edit::youtubeChapters(m_p.reperes, m_p.duration()));
			m_status->setText(T("Chapitres copiés : collez-les dans la description YouTube."));
		} else if (got == addCh) {
			snapshot();
			m_p.reperes.push_back({m_ms, "chapitre", QString(T("Chapitre %1")).arg(chapters + 1)});
			std::sort(m_p.reperes.begin(), m_p.reperes.end(),
				  [](const Repere &a, const Repere &b) { return a.ms < b.ms; });
			changed(false);
		}
	});
	tools->addWidget(m_status, 1);
	tools->addSpacing(10);
	tools->addWidget(zout);
	tools->addWidget(zin);
	tl->addLayout(tools);
	m_timeline = new StudioTimeline(this);
	tl->addWidget(m_timeline, 1);
	// Fixed share of the height, whatever page is shown (panels must not push the timeline).
	m_timelineBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
	m_viewer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
	root->addWidget(m_timelineBox, 2);
	connect(selectBtn, &QPushButton::clicked, this, [this] { m_timeline->setBlade(false); });
	connect(m_bladeBtn, &QPushButton::clicked, this, [this] { m_timeline->setBlade(true); });
	connect(cutHere, &QPushButton::clicked, this, &StudioMontage::bladeAtPlayhead);
	connect(del, &QPushButton::clicked, this, [this] { deleteSelected(false); });
	connect(ripple, &QPushButton::clicked, this, [this] { deleteSelected(true); });
	connect(undoBtn, &QPushButton::clicked, this, &StudioMontage::undo);
	connect(redoBtn, &QPushButton::clicked, this, &StudioMontage::redo);
	connect(zin, &QPushButton::clicked, this, [this] { m_timeline->zoomBy(1.4); });
	connect(zout, &QPushButton::clicked, this, [this] { m_timeline->zoomBy(1 / 1.4); });

	// Pages.
	m_left->addWidget(buildMediaPage());
	m_left->addWidget(buildEditPanel());
	m_left->addWidget(buildColorPanel());
	m_left->addWidget(buildSoundPanel());
	m_left->addWidget(buildExportPage());
	m_right->addWidget([this] {
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		l->addWidget(section(T("Média sélectionné")));
		m_mediaInfo = hint(T("Clique un média pour le voir."));
		l->addWidget(m_mediaInfo);
		for (int t = 0; t < kDefaultTracks; ++t) {
			auto *b = pill(T("Ajouter sur V%1").arg(t + 1));
			connect(b, &QPushButton::clicked, this, [this, t] {
				if (!m_bin->currentItem())
					return;
				snapshot();
				const QString id = m_bin->currentItem()->data(Qt::UserRole).toString();
				const Media *m = m_p.mediaById(id);
				const int track = m && m->kind == Media::Audio ? kA1 + t : t;
				select(m_p.addToTimeline(id, track, -1));
				changed();
			});
			l->addWidget(b);
		}
		l->addStretch();
		return w;
	}());
	m_right->addWidget(buildInspector());
	m_right->addWidget(buildColorNodes());
	m_right->addWidget([this] {
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		l->addWidget(section(T("Son du clip")));
		m_soundInfo = hint(T("Sélectionne un clip son (pistes A) ou une vidéo."));
		l->addWidget(m_soundInfo);
		auto *f = new QFormLayout;
		m_volume = slider(0, 200, 100);
		m_fadeIn = spin(0, 10, 0.1, 1, " s");
		m_fadeOut = spin(0, 10, 0.1, 1, " s");
		m_mute = new QCheckBox(T("Couper le son de ce clip"));
		f->addRow(T("Volume"), m_volume);
		f->addRow(T("Fondu d'entrée"), m_fadeIn);
		f->addRow(T("Fondu de sortie"), m_fadeOut);
		l->addLayout(f);
		l->addWidget(m_mute);
		auto *vk = new QHBoxLayout;
		auto *vAdd = pill(T("◆ Clé de volume ici"));
		auto *vPrev = pill(T("◀"));
		auto *vNext = pill(T("▶"));
		auto *vDel = pill(T("Supprimer"));
		vk->addWidget(vAdd, 1);
		vk->addWidget(vPrev);
		vk->addWidget(vNext);
		vk->addWidget(vDel);
		l->addLayout(vk);
		m_volKeyInfo = hint(QString());
		l->addWidget(m_volKeyInfo);
		connect(vAdd, &QPushButton::clicked, this, [this] { addKey(true); });
		connect(vPrev, &QPushButton::clicked, this, [this] { jumpKey(-1, true); });
		connect(vNext, &QPushButton::clicked, this, [this] { jumpKey(1, true); });
		connect(vDel, &QPushButton::clicked, this, [this] { removeKey(true); });
		l->addWidget(section(T("Nettoyer la voix de ce clip")));
		auto *cfx = new FxEditor(true);
		m_clipFx = cfx;
		l->addWidget(cfx);
		cfx->changed = [this](const AudioFx &f) {
			Clip *c = sel();
			if (!c || m_syncing)
				return;
			snapshot();
			for (Clip &o : m_p.clips)
				if ((o.id == c->id || (!c->link.isEmpty() && o.link == c->link)) && isAudioTrack(o.track))
					o.fx = f;
			changed(false);
		};
		l->addWidget(hint(T("Le débruitage baisse le souffle et le bruit de fond entre les phrases. Le compresseur égalise les voix fortes et faibles.")));
		l->addWidget(hint(T("Le ralenti et l'accéléré changent aussi la hauteur du son, comme une bande. Pour un ralenti, coupe souvent le son et pose une musique sur A2.")));
		l->addStretch();
		auto apply = [this] {
			if (m_syncing)
				return;
			Clip *c = sel();
			if (!c)
				return;
			snapshot();
			// A video clip edits its linked sound.
			for (Clip &o : m_p.clips)
				if ((o.id == c->id || (!c->link.isEmpty() && o.link == c->link)) && isAudioTrack(o.track)) {
					bool volKeys = false;
					for (const Keyframe &k : o.keys)
						volKeys |= k.volume >= 0;
					if (volKeys) {
						// With volume keys, the slider sets the level at the playhead.
						Keyframe k;
						k.t = std::clamp<qint64>(m_ms - o.start, 0, o.length());
						const int at = o.keyAt(k.t, qint64(1000 / std::max(1.0, double(m_p.fps))));
						if (at >= 0)
							k = o.keys[at];
						k.xf = o.transformAt(k.t);
						k.volume = m_volume->value() / 100.0;
						o.setKey(k);
					} else {
						o.volume = m_volume->value() / 100.0;
					}
					o.fadeIn = qint64(m_fadeIn->value() * 1000);
					o.fadeOut = qint64(m_fadeOut->value() * 1000);
					o.muted = m_mute->isChecked();
				}
			changed(false);
		};
		connect(m_volume, &QSlider::valueChanged, this, apply);
		connect(m_fadeIn, &QDoubleSpinBox::valueChanged, this, apply);
		connect(m_fadeOut, &QDoubleSpinBox::valueChanged, this, apply);
		connect(m_mute, &QCheckBox::toggled, this, apply);
		return w;
	}());
	m_right->addWidget([this] {
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		l->addWidget(section(T("Export")));
		m_exportInfo = hint(QString());
		l->addWidget(m_exportInfo);
		m_progress = new QProgressBar;
		m_progress->setRange(0, 1000);
		m_progress->setValue(0);
		l->addWidget(m_progress);
		m_exportBtn = pill(T("Exporter le film"), "autoButton");
		m_cancelBtn = pill(T("Annuler"));
		m_cancelBtn->setEnabled(false);
		l->addWidget(m_exportBtn);
		l->addWidget(m_cancelBtn);
		auto *open = pill(T("Ouvrir le dossier des exports"));
		l->addWidget(open);
		l->addWidget(section(T("File d'attente")));
		l->addWidget(hint(T("Prépare plusieurs versions (16:9 YouTube, 9:16 Reels, une autre timeline…) puis lance-les d'un coup, par exemple la nuit.")));
		m_queueList = new QListWidget;
		m_queueList->setMinimumHeight(150);
		l->addWidget(m_queueList);
		auto *qr = new QHBoxLayout;
		auto *addQ = pill(T("＋ Ajouter cette version"));
		auto *runQ = pill(T("Lancer la file"), "autoButton");
		qr->addWidget(addQ, 1);
		qr->addWidget(runQ, 1);
		l->addLayout(qr);
		auto *clearQ = pill(T("Vider la file"));
		l->addWidget(clearQ);
		l->addStretch();
		connect(addQ, &QPushButton::clicked, this, &StudioMontage::queueExport);
		connect(runQ, &QPushButton::clicked, this, [this] { runJobs(true); });
		connect(clearQ, &QPushButton::clicked, this, [this] {
			if (m_exporting)
				return;
			m_queue.clear();
			m_queueList->clear();
		});
		connect(m_exportBtn, &QPushButton::clicked, this, &StudioMontage::startExport);
		connect(m_cancelBtn, &QPushButton::clicked, this, [this] { m_cancel = true; });
		connect(open, &QPushButton::clicked, this, [] {
			const QString d = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/StudioSpace";
			QDir().mkpath(d);
			QDesktopServices::openUrl(QUrl::fromLocalFile(d));
		});
		return w;
	}());

	// Page bar (bottom), as in DaVinci Resolve.
	auto *bar = new QHBoxLayout;
	bar->addStretch();
	m_pages = new QButtonGroup(this);
	const QStringList names = {T("Médias"), T("Montage"), T("Couleur"), T("Son"), T("Export")};
	for (int i = 0; i < names.size(); ++i) {
		auto *b = pill(names[i], "tab");
		b->setCheckable(true);
		b->setMinimumWidth(110);
		m_pages->addButton(b, i);
		bar->addWidget(b);
	}
	bar->addStretch();
	root->addLayout(bar);
	connect(m_pages, &QButtonGroup::idClicked, this, &StudioMontage::showPage);

	connect(m_worker, &ViewerWorker::ready, this, [this](QImage img, qint64) {
		m_viewer->setImage(img);
		if (m_page == 2 && m_scope)
			m_scope->setImage(img);
	});
	m_timer = new QTimer(this);
	m_timer->setInterval(15);
	connect(m_timer, &QTimer::timeout, this, &StudioMontage::tick);
	auto *autosave = new QTimer(this);
	autosave->setInterval(20000);
	connect(autosave, &QTimer::timeout, this, &StudioMontage::autoSave);
	autosave->start();

	// The last project, or a new one that follows the live settings.
	QString file = projectFile;
	if (file.isEmpty())
		file = appsettings::get("montage/dernier").toString();
	bool ok = false;
	if (!file.isEmpty() && QFileInfo::exists(file))
		m_p = Project::load(file, &ok);
	if (ok)
		m_file = file;
	else
		newProject();
	m_pages->button(1)->setChecked(true);
	showPage(1);
	changed();
}

StudioMontage::~StudioMontage()
{
	m_cancel = true;
	m_audio->stop();
	m_thread.quit();
	m_thread.wait();
	delete m_clock;
}

QWidget *StudioMontage::buildHeader()
{
	auto *w = new QWidget;
	auto *l = new QHBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	auto *logo = new QLabel;
	logo->setPixmap(QPixmap(":/images/logo_bleu_texteblanc_capsule.png").scaledToHeight(28, Qt::SmoothTransformation));
	l->addWidget(logo);
	m_title = new QLabel;
	m_title->setStyleSheet("font-family: 'Sora'; font-size: 16px; font-weight: 600; color: white; margin-left: 10px;");
	l->addWidget(m_title);
	l->addStretch();
	// A live recording: what was recorded since comes in, the editing stays.
	m_refreshBtn = pill(T("⟳ Actualiser le direct"));
	m_refreshBtn->setToolTip(T("Ajoute au montage ce que la régie a enregistré depuis (caméras, repères, sous-titres), sans toucher au montage déjà fait."));
	m_refreshBtn->setVisible(false);
	l->addWidget(m_refreshBtn);
	connect(m_refreshBtn, &QPushButton::clicked, this, [this] {
		snapshot();
		QString err;
		const qint64 added = refreshFromRecording(m_p, &err);
		if (added <= 0) {
			m_undo.pop_back();
			m_status->setText(err.isEmpty() ? T("Rien de nouveau dans l'enregistrement.") : err);
			return;
		}
		m_thumbs.clear();
		refreshBin();
		changed();
		refreshMulticam(true);
		m_status->setText(QString(T("+%1 s du direct ajoutées.")).arg(added / 1000));
	});
	auto *nouveau = pill(T("Nouveau"));
	auto *ouvrir = pill(T("Ouvrir…"));
	auto *enreg = pill(T("Enregistrer"));
	auto *enregSous = pill(T("Enregistrer sous…"));
	for (QPushButton *b : {nouveau, ouvrir, enreg, enregSous})
		l->addWidget(b);
	connect(nouveau, &QPushButton::clicked, this, [this] {
		saveProject();
		newProject();
		changed();
	});
	connect(ouvrir, &QPushButton::clicked, this, &StudioMontage::openProject);
	connect(enreg, &QPushButton::clicked, this, [this] { saveProject(); });
	connect(enregSous, &QPushButton::clicked, this, [this] { saveProject(true); });
	return w;
}

// --- Médias page -----------------------------------------------------------------------------

QWidget *StudioMontage::buildMediaPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	l->addWidget(section(T("Bibliothèque de médias")));
	auto *row = new QHBoxLayout;
	auto *imp = pill(T("Importer…"));
	auto *rec = pill(T("Derniers enregistrements"));
	row->addWidget(imp);
	row->addWidget(rec);
	l->addLayout(row);
	m_bin = new QListWidget;
	m_bin->setViewMode(QListView::IconMode);
	m_bin->setIconSize(QSize(132, 74));
	m_bin->setGridSize(QSize(142, 104));
	m_bin->setResizeMode(QListView::Adjust);
	m_bin->setMovement(QListView::Static);
	m_bin->setDragEnabled(true);
	m_bin->setWordWrap(true);
	l->addWidget(m_bin, 1);
	l->addWidget(hint(T("Glisse un média sur la timeline, ou dépose des fichiers de l'ordinateur ici. Vidéos, sons et images de toute sorte.")));
	connect(imp, &QPushButton::clicked, this, [this] {
		const QStringList files = QFileDialog::getOpenFileNames(this, T("Importer des médias"), QString(),
			T("Médias") + " (*.mp4 *.mov *.mkv *.avi *.m4v *.webm *.mts *.mxf *.flv *.mp3 *.wav *.m4a *.aac *.flac *.ogg *.png *.jpg *.jpeg *.webp *.heic *.tif *.tiff *.bmp *.gif);;" + T("Tous les fichiers") + " (*)");
		importFiles(files);
	});
	connect(rec, &QPushButton::clicked, this, [this] {
		const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
		QStringList files = Montage::recentFiles(folder);
		if (files.isEmpty())
			files = Montage::recentFiles(folder + "/StudioSpace");
		if (files.isEmpty()) {
			m_status->setText(T("Aucun enregistrement trouvé dans le dossier Vidéos."));
			return;
		}
		importFiles(files.mid(0, 8));
	});
	connect(m_bin, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
		if (!it)
			return;
		const Media *m = m_p.mediaById(it->data(Qt::UserRole).toString());
		if (!m)
			return;
		QString info = QString("<b>%1</b><br>").arg(m->name().toHtmlEscaped());
		if (m->kind != Media::Audio && m->width > 0)
			info += QString("%1 × %2").arg(m->width).arg(m->height);
		if (m->fps > 0)
			info += QString(" · %1 i/s").arg(m->fps, 0, 'f', 2);
		if (m->durationMs > 0)
			info += QString("<br>%1").arg(tc(m->durationMs, 30).mid(3, 5));
		info += "<br>" + (m->kind == Media::Image ? T("Image") : m->kind == Media::Audio ? T("Son") : m->hasAudio ? T("Vidéo avec son") : T("Vidéo"));
		m_mediaInfo->setText(info);
		m_viewer->setImage(edit::Renderer().mediaFrame(*m, std::min<qint64>(1000, m->durationMs / 3), 1280, 720));
	});
	// Drag from the bin: the media id.
	m_bin->setDragDropMode(QAbstractItemView::DragOnly);
	m_bin->installEventFilter(this);
	connect(m_bin, &QListWidget::itemPressed, this, [this](QListWidgetItem *it) {
		if (!(QApplication::mouseButtons() & Qt::LeftButton))
			return;
		auto *drag = new QDrag(m_bin);
		auto *mime = new QMimeData;
		mime->setData("application/x-studiospace-media", it->data(Qt::UserRole).toString().toUtf8());
		drag->setMimeData(mime);
		drag->setPixmap(it->icon().pixmap(96, 54));
		drag->exec(Qt::CopyAction);
	});
	return w;
}

void StudioMontage::importFiles(const QStringList &files, int track, qint64 at)
{
	if (files.isEmpty())
		return;
	snapshot();
	QStringList bad;
	QString last;
	for (const QString &f : files) {
		QString err;
		const QString id = m_p.importMedia(f, &err);
		if (id.isEmpty()) {
			bad << QFileInfo(f).fileName();
			continue;
		}
		if (track >= 0) {
			last = m_p.addToTimeline(id, track, at);
			// Subtitles of a StudioSpace recording come along.
			const QString srt = QFileInfo(f).path() + "/" + QFileInfo(f).completeBaseName() + ".srt";
			if (QFileInfo::exists(srt) && !m_p.transcripts.contains(id))
				setTranscriptFromLines(m_p, id, readSrt(srt)); // what is said, for the text and the search
			if (QFileInfo::exists(srt))
				if (const Clip *c = m_p.clipById(last))
					for (const SubLine &s : readSrt(srt))
						if (s.b > c->in && s.a < c->out)
							m_p.subtitles.push_back({c->start + qint64((std::max(s.a, c->in) - c->in) / c->speed),
										 c->start + qint64((std::min(s.b, c->out) - c->in) / c->speed), s.text});
			if (const Clip *c = m_p.clipById(last))
				at = c->end();
		}
	}
	if (!last.isEmpty())
		select(last);
	if (!bad.isEmpty())
		m_status->setText(T("Illisible : %1").arg(bad.join(", ")));
	changed();
}

void StudioMontage::refreshBin()
{
	for (QListWidget *list : {m_bin, m_binSmall}) {
		if (!list)
			continue;
		const QString cur = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString();
		list->clear();
		for (const Media &m : m_p.media) {
			auto *it = new QListWidgetItem(QIcon(QPixmap::fromImage(thumbnail(m.id))), m.name());
			it->setData(Qt::UserRole, m.id);
			it->setToolTip(m.path);
			list->addItem(it);
			if (m.id == cur)
				list->setCurrentItem(it);
		}
	}
}

QImage StudioMontage::thumbnail(const QString &mediaId)
{
	auto it = m_thumbs.find(mediaId);
	if (it != m_thumbs.end())
		return it.value();
	const Media *m = m_p.mediaById(mediaId);
	QImage img(160, 90, QImage::Format_RGB32);
	img.fill(QColor("#14532d"));
	if (m && m->kind != Media::Audio) {
		const QImage f = edit::Renderer().mediaFrame(*m, std::min<qint64>(1000, m->durationMs / 3), 160, 90);
		if (!f.isNull()) {
			img.fill(Qt::black);
			QPainter p(&img);
			p.drawImage((160 - f.width()) / 2, (90 - f.height()) / 2, f);
		}
	} else {
		QPainter p(&img);
		p.setPen(QPen(QColor(255, 255, 255, 140), 2));
		for (int x = 8; x < 152; x += 5) {
			const int h = int(8 + 26 * std::abs(std::sin(x * 0.4) * std::cos(x * 0.09)));
			p.drawLine(x, 45 - h, x, 45 + h);
		}
	}
	m_thumbs.insert(mediaId, img);
	return img;
}

// --- Montage page ------------------------------------------------------------------------------

QWidget *StudioMontage::buildEditPanel()
{
	auto *tabs = new QTabWidget;
	// Media (small bin).
	{
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		m_binSmall = new QListWidget;
		m_binSmall->setViewMode(QListView::IconMode);
		m_binSmall->setIconSize(QSize(120, 68));
		m_binSmall->setGridSize(QSize(132, 96));
		m_binSmall->setResizeMode(QListView::Adjust);
		m_binSmall->setMovement(QListView::Static);
		m_binSmall->setWordWrap(true);
		l->addWidget(m_binSmall);
		l->addWidget(hint(T("Glisse sur la timeline, ou double-clique pour ajouter à la fin de V1.")));
		connect(m_binSmall, &QListWidget::itemPressed, this, [this](QListWidgetItem *it) {
			auto *drag = new QDrag(m_binSmall);
			auto *mime = new QMimeData;
			mime->setData("application/x-studiospace-media", it->data(Qt::UserRole).toString().toUtf8());
			drag->setMimeData(mime);
			drag->setPixmap(it->icon().pixmap(96, 54));
			drag->exec(Qt::CopyAction);
		});
		connect(m_binSmall, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
			snapshot();
			select(m_p.addToTimeline(it->data(Qt::UserRole).toString(), 0, -1));
			changed();
		});
		tabs->addTab(w, T("Médias"));
	}
	// Transitions.
	{
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		auto *list = new QListWidget;
		for (const Named &n : transitionIds()) {
			auto *it = new QListWidgetItem(T(n.name));
			it->setData(Qt::UserRole, n.id);
			list->addItem(it);
		}
		l->addWidget(list);
		l->addWidget(hint(T("Double-clique : la transition s'applique au début du clip sélectionné (sur la coupe avec le clip d'avant).")));
		connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { applyTransition(it->data(Qt::UserRole).toString()); });
		tabs->addTab(w, T("Transitions"));
	}
	// Titles and intros.
	{
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		l->addWidget(section(T("Titres")));
		auto *titles = new QListWidget;
		for (const Named &n : titleStyles()) {
			auto *it = new QListWidgetItem(T(n.name));
			it->setData(Qt::UserRole, n.id);
			titles->addItem(it);
		}
		l->addWidget(titles, 1);
		l->addWidget(section(T("Intros StudioSpace")));
		auto *intros = new QListWidget;
		for (const Named &n : introTemplates()) {
			auto *it = new QListWidgetItem(T(n.name));
			it->setData(Qt::UserRole, n.id);
			intros->addItem(it);
		}
		l->addWidget(intros, 1);
		auto *plate = pill(T("Fond de couleur / dégradé"));
		l->addWidget(plate);
		l->addWidget(hint(T("Double-clique : posé au curseur (titres sur V3, intros et fonds sur V1). Le texte, les couleurs et le logo se changent à droite.")));
		connect(titles, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { addGenerated("titre", it->data(Qt::UserRole).toString()); });
		connect(intros, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { addGenerated("intro", it->data(Qt::UserRole).toString()); });
		connect(plate, &QPushButton::clicked, this, [this] { addGenerated("couleur", "degrade"); });
		tabs->addTab(w, T("Titres"));
	}
	// Effects.
	{
		auto *w = new QWidget;
		auto *l = new QVBoxLayout(w);
		auto *list = new QListWidget;
		for (const Named &n : effectIds()) {
			auto *it = new QListWidgetItem(T(n.name));
			it->setData(Qt::UserRole, n.id);
			list->addItem(it);
		}
		l->addWidget(list);
		l->addWidget(hint(T("Double-clique pour ajouter l'effet au clip sélectionné. Son dosage se règle à droite.")));
		connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { addEffect(it->data(Qt::UserRole).toString()); });
		tabs->addTab(w, T("Effets"));
	}
	m_editTabs = tabs;
	m_mcPage = buildMulticam();
	tabs->addTab(m_mcPage, T("Multicam"));
	m_momentsPage = buildMoments();
	tabs->addTab(m_momentsPage, T("★ Moments"));
	m_aiPage = buildAiPanel();
	tabs->addTab(m_aiPage, T("✦ IA"));
	return tabs;
}

QWidget *StudioMontage::buildInspector()
{
	m_inspStack = new QStackedWidget;
	auto *empty = new QWidget;
	auto *el = new QVBoxLayout(empty);
	el->addWidget(section(T("Inspecteur")));
	el->addWidget(hint(T("Clique un clip sur la timeline pour régler sa position, sa vitesse, ses animations, sa transition et ses effets.")));
	el->addStretch();
	m_inspStack->addWidget(empty);

	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	m_inspTitle = new QLabel;
	m_inspTitle->setStyleSheet("font-family: 'Sora'; font-size: 15px; font-weight: 600; color: white;");
	m_inspTitle->setWordWrap(true);
	l->addWidget(m_inspTitle);

	// Text (titles, intros).
	auto *textBox = new QWidget;
	textBox->setObjectName("textBox");
	auto *tl = new QFormLayout(textBox);
	tl->setContentsMargins(0, 0, 0, 0);
	m_text = new QLineEdit;
	m_subtext = new QLineEdit;
	m_style = new QComboBox;
	tl->addRow(T("Texte"), m_text);
	tl->addRow(T("Sous-texte"), m_subtext);
	tl->addRow(T("Modèle"), m_style);
	auto *cols = new QHBoxLayout;
	const char *colNames[3] = {"Couleur 1", "Couleur 2", "Texte"};
	for (int i = 0; i < 3; ++i) {
		m_colBtn[i] = pill(T(colNames[i]));
		cols->addWidget(m_colBtn[i]);
		connect(m_colBtn[i], &QPushButton::clicked, this, [this, i] {
			Clip *c = sel();
			if (!c)
				return;
			QString &target = i == 0 ? c->color : i == 1 ? c->color2 : c->textColor;
			QColorDialog dlg(QColor(target), this);
			dlg.setOption(QColorDialog::DontUseNativeDialog);
			dlg.setStyleSheet("QWidget { background: #0D1846; color: white; } QLineEdit, QSpinBox { background: #070B24; }");
			if (dlg.exec() != QDialog::Accepted)
				return;
			snapshot();
			c = sel();
			(i == 0 ? c->color : i == 1 ? c->color2 : c->textColor) = dlg.selectedColor().name();
			changed(false);
			refreshInspector();
		});
	}
	tl->addRow(cols);
	auto *logoBtn = pill(T("Logo de l'intro : choisir une image…"));
	tl->addRow(logoBtn);
	connect(logoBtn, &QPushButton::clicked, this, [this] {
		Clip *c = sel();
		if (!c || c->kind != "intro")
			return;
		const QString f = QFileDialog::getOpenFileName(this, T("Logo"), QString(), T("Images") + " (*.png *.jpg *.jpeg *.svg *.webp)");
		if (f.isEmpty())
			return;
		snapshot();
		const QString id = m_p.importMedia(f);
		if (Clip *cc = sel())
			cc->mediaId = id;
		changed();
	});
	l->addWidget(textBox);
	auto applyText = [this] {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		c = sel();
		c->text = m_text->text();
		c->subtext = m_subtext->text();
		c->style = m_style->currentData().toString();
		changed(false);
	};
	connect(m_text, &QLineEdit::editingFinished, this, applyText);
	connect(m_subtext, &QLineEdit::editingFinished, this, applyText);
	connect(m_style, &QComboBox::currentIndexChanged, this, applyText);

	// Picture.
	l->addWidget(section(T("Image")));
	auto *xl = new QFormLayout;
	const char *xfNames[5] = {"Position X", "Position Y", "Taille", "Rotation", "Opacité"};
	m_xfSpin[0] = spin(-2, 2, 0.01, 3);
	m_xfSpin[1] = spin(-2, 2, 0.01, 3);
	m_xfSpin[2] = spin(1, 800, 5, 0, " %");
	m_xfSpin[3] = spin(-360, 360, 1, 1, QStringLiteral("°"));
	m_xfSpin[4] = spin(0, 100, 5, 0, " %");
	for (int i = 0; i < 5; ++i)
		xl->addRow(T(xfNames[i]), m_xfSpin[i]);
	l->addLayout(xl);
	m_animated = new QCheckBox(T("Animer du début à la fin du clip (Ken Burns)"));
	l->addWidget(m_animated);
	auto *setEnd = pill(T("Ces réglages = fin du mouvement"));
	l->addWidget(setEnd);
	l->addWidget(hint(T("Coche l'animation : les réglages ci-dessus deviennent le départ. Change-les puis clique « fin du mouvement ».")));

	// Key frames, as in DaVinci: as many as needed, each with its curve.
	l->addWidget(section(T("Images clés")));
	auto *kg = new QGridLayout;
	auto *kAdd = pill(T("◆ Clé ici"));
	auto *kPrev = pill(T("◀ Précédente"));
	auto *kNext = pill(T("Suivante ▶"));
	auto *kDel = pill(T("Supprimer"));
	kAdd->setToolTip(T("Pose une image clé à la tête de lecture (Alt+K)"));
	kAdd->setShortcut(QKeySequence(Qt::ALT | Qt::Key_K));
	kg->addWidget(kAdd, 0, 0);
	kg->addWidget(kDel, 0, 1);
	kg->addWidget(kPrev, 1, 0);
	kg->addWidget(kNext, 1, 1);
	l->addLayout(kg);
	auto *ef = new QFormLayout;
	m_keyEase = new QComboBox;
	for (const Named &n : easeIds())
		m_keyEase->addItem(T(n.name), n.id);
	ef->addRow(T("Courbe vers la suivante"), m_keyEase);
	l->addLayout(ef);
	m_keyInfo = hint(QString());
	l->addWidget(m_keyInfo);
	connect(kAdd, &QPushButton::clicked, this, [this] { addKey(false); });
	connect(kPrev, &QPushButton::clicked, this, [this] { jumpKey(-1, false); });
	connect(kNext, &QPushButton::clicked, this, [this] { jumpKey(1, false); });
	connect(kDel, &QPushButton::clicked, this, [this] { removeKey(false); });
	connect(m_keyEase, &QComboBox::currentIndexChanged, this, [this] {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		const int i = c->keyAt(m_ms - c->start, qint64(1000 / std::max(1.0, double(m_p.fps))));
		if (i < 0)
			return;
		snapshot();
		c = sel();
		c->keys[i].ease = m_keyEase->currentData().toString();
		changed(false);
	});

	auto applyXf = [this](bool asEnd) {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		c = sel();
		Transform t;
		t.x = m_xfSpin[0]->value();
		t.y = m_xfSpin[1]->value();
		t.scale = m_xfSpin[2]->value() / 100;
		t.rotation = m_xfSpin[3]->value();
		t.opacity = m_xfSpin[4]->value() / 100;
		if (!c->keys.isEmpty() && !asEnd) {
			// With key frames, a change sets (or adds) the key at the playhead.
			Keyframe k;
			k.t = std::clamp<qint64>(m_ms - c->start, 0, c->length());
			const int at = c->keyAt(k.t, qint64(1000 / std::max(1.0, double(m_p.fps))));
			if (at >= 0) {
				k.t = c->keys[at].t;
				k.ease = c->keys[at].ease;
			}
			k.xf = t;
			c->setKey(k);
			changed(false);
			refreshKeys();
			return;
		}
		if (asEnd) {
			c->xfEnd = t;
			c->animated = true;
		} else {
			c->xf = t;
			if (!c->animated)
				c->xfEnd = t;
		}
		changed(false);
	};
	for (QDoubleSpinBox *s : m_xfSpin)
		connect(s, &QDoubleSpinBox::valueChanged, this, [applyXf] { applyXf(false); });
	connect(setEnd, &QPushButton::clicked, this, [applyXf] { applyXf(true); });
	connect(m_animated, &QCheckBox::toggled, this, [this](bool on) {
		if (m_syncing)
			return;
		if (Clip *c = sel()) {
			snapshot();
			c = sel();
			c->animated = on;
			if (on && c->xfEnd == c->xf)
				c->xfEnd.scale = c->xf.scale * 1.12; // a gentle push-in to start with
			changed(false);
		}
	});

	// Chroma key (green / blue screen).
	l->addWidget(section(T("Incrustation (fond vert ou bleu)")));
	m_keyOn = new QCheckBox(T("Rendre le fond transparent"));
	l->addWidget(m_keyOn);
	auto *kr = new QHBoxLayout;
	auto *kGreen = pill(T("Vert"));
	auto *kBlue = pill(T("Bleu"));
	m_keyPick = pill(T("Pipette"));
	m_keyPick->setCheckable(true);
	kr->addWidget(kGreen);
	kr->addWidget(kBlue);
	kr->addWidget(m_keyPick);
	l->addLayout(kr);
	auto *kf = new QFormLayout;
	const char *kn[3] = {"Tolérance", "Douceur des bords", "Retirer le reflet vert"};
	for (int i = 0; i < 3; ++i) {
		m_keyS[i] = slider(0, 100, 0);
		kf->addRow(T(kn[i]), m_keyS[i]);
	}
	l->addLayout(kf);
	m_keyInfoLbl = hint(T("Mets la personne filmée sur fond vert en V2 et le décor (photo, vidéo) en V1 : le décor apparaît derrière."));
	l->addWidget(m_keyInfoLbl);
	auto pushKey = [this](const QString &color) {
		if (m_syncing || !sel())
			return;
		snapshot();
		ChromaKey &k = sel()->key;
		k.on = m_keyOn->isChecked() || !color.isEmpty();
		if (!color.isEmpty())
			k.color = color;
		k.tolerance = m_keyS[0]->value() / 100.0;
		k.softness = m_keyS[1]->value() / 100.0;
		k.spill = m_keyS[2]->value() / 100.0;
		changed(false);
		if (!color.isEmpty())
			refreshInspector();
	};
	connect(m_keyOn, &QCheckBox::toggled, this, [pushKey] { pushKey(QString()); });
	for (QSlider *sl : m_keyS)
		connect(sl, &QSlider::valueChanged, this, [pushKey] { pushKey(QString()); });
	connect(kGreen, &QPushButton::clicked, this, [pushKey] { pushKey("#00b140"); });
	connect(kBlue, &QPushButton::clicked, this, [pushKey] { pushKey("#0047bb"); });
	connect(m_keyPick, &QPushButton::toggled, this, [this](bool on) {
		m_pickFor = on ? 2 : 0;
		m_viewer->setPicking(on);
	});
	connect(m_viewer, &StudioViewer::picked, this, [this, pushKey](QPointF f) {
		if (m_pickFor != 2 || !sel())
			return;
		// The screen's colour on the camera picture itself (before any key or grade).
		Clip raw = *sel();
		raw.key = ChromaKey();
		const qint64 at = std::clamp<qint64>(m_ms, raw.start, raw.end() - 1);
		const QImage img = Renderer().clipFrame(m_p, raw, at, 480, 270, false);
		m_keyPick->setChecked(false);
		if (img.isNull())
			return;
		const QColor col = img.pixelColor(std::clamp(int(f.x() * img.width()), 0, img.width() - 1),
						  std::clamp(int(f.y() * img.height()), 0, img.height() - 1));
		pushKey(col.name());
	});

	// Stabilisation.
	l->addWidget(section(T("Stabilisation")));
	m_stabOn = new QCheckBox(T("Stabiliser ce plan (caméra à la main, téléphone)"));
	l->addWidget(m_stabOn);
	auto *analyze = pill(T("Analyser le tremblement"));
	l->addWidget(analyze);
	auto *sf = new QFormLayout;
	m_stabS[0] = slider(0, 100, 60);
	m_stabS[1] = slider(0, 30, 6);
	sf->addRow(T("Calme de la caméra"), m_stabS[0]);
	sf->addRow(T("Zoom pour cacher les bords"), m_stabS[1]);
	l->addLayout(sf);
	m_stabInfo = hint(QString());
	l->addWidget(m_stabInfo);
	connect(analyze, &QPushButton::clicked, this, &StudioMontage::analyzeShake);
	auto pushStab = [this] {
		if (m_syncing || !sel())
			return;
		snapshot();
		Stabilize &st = sel()->stab;
		st.on = m_stabOn->isChecked();
		const double smooth = m_stabS[0]->value() / 100.0;
		if (std::abs(smooth - st.smooth) > 1e-6 && !st.motion.isEmpty())
			st.path = stabilizePath(st.motion, smooth);
		st.smooth = smooth;
		st.zoom = 1 + m_stabS[1]->value() / 100.0;
		changed(false);
		if (st.on && st.motion.isEmpty())
			analyzeShake();
	};
	connect(m_stabOn, &QCheckBox::toggled, this, pushStab);
	for (QSlider *sl : m_stabS)
		connect(sl, &QSlider::valueChanged, this, pushStab);

	// Speed.
	l->addWidget(section(T("Vitesse")));
	auto *sp = new QGridLayout;
	m_speed = spin(10, 800, 5, 0, " %");
	sp->addWidget(m_speed, 0, 0);
	int k = 1;
	for (int v : {25, 50, 100, 200, 400}) {
		auto *b = pill(QString("%1 %").arg(v));
		sp->addWidget(b, k / 3, k % 3);
		++k;
		connect(b, &QPushButton::clicked, this, [this, v] { m_speed->setValue(v); });
	}
	l->addLayout(sp);
	m_reverse = new QCheckBox(T("Lecture à l'envers"));
	m_smooth = new QCheckBox(T("Ralenti fluide (images fondues)"));
	l->addWidget(m_reverse);
	l->addWidget(m_smooth);
	connect(m_speed, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		if (m_syncing || !sel())
			return;
		snapshot();
		m_p.setSpeed(m_sel, v / 100);
		changed();
	});
	auto applyFlags = [this] {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		c = sel();
		for (Clip &o : m_p.clips)
			if (o.id == c->id || (!c->link.isEmpty() && o.link == c->link)) {
				o.reverse = m_reverse->isChecked();
				o.smoothSlow = m_smooth->isChecked();
			}
		changed(false);
	};
	connect(m_reverse, &QCheckBox::toggled, this, applyFlags);
	connect(m_smooth, &QCheckBox::toggled, this, applyFlags);

	// Animations.
	l->addWidget(section(T("Animations")));
	auto *al = new QGridLayout;
	m_animIn = new QComboBox;
	m_animOut = new QComboBox;
	for (QComboBox *cb : {m_animIn, m_animOut}) {
		cb->addItem(T("Aucune"), QString());
		for (const Named &n : animationIds())
			cb->addItem(T(n.name), n.id);
	}
	m_animInMs = spin(0.1, 5, 0.1, 1, " s");
	m_animOutMs = spin(0.1, 5, 0.1, 1, " s");
	al->addWidget(new QLabel(T("Entrée")), 0, 0);
	al->addWidget(m_animIn, 0, 1);
	al->addWidget(m_animInMs, 0, 2);
	al->addWidget(new QLabel(T("Sortie")), 1, 0);
	al->addWidget(m_animOut, 1, 1);
	al->addWidget(m_animOutMs, 1, 2);
	l->addLayout(al);

	// Transition.
	l->addWidget(section(T("Transition d'ouverture")));
	auto *trl = new QHBoxLayout;
	m_trans = new QComboBox;
	m_trans->addItem(T("Coupe franche"), QString());
	for (const Named &n : transitionIds())
		m_trans->addItem(T(n.name), n.id);
	m_transMs = spin(0.1, 4, 0.1, 1, " s");
	trl->addWidget(m_trans, 1);
	trl->addWidget(m_transMs);
	l->addLayout(trl);
	auto applyAnim = [this] {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		c = sel();
		c->animIn = m_animIn->currentData().toString();
		c->animOut = m_animOut->currentData().toString();
		c->animInMs = qint64(m_animInMs->value() * 1000);
		c->animOutMs = qint64(m_animOutMs->value() * 1000);
		c->transition = m_trans->currentData().toString();
		c->transitionMs = c->transition.isEmpty() ? 0 : qint64(m_transMs->value() * 1000);
		changed(false);
	};
	for (QComboBox *cb : {m_animIn, m_animOut, m_trans})
		connect(cb, &QComboBox::currentIndexChanged, this, applyAnim);
	for (QDoubleSpinBox *s : {m_animInMs, m_animOutMs, m_transMs})
		connect(s, &QDoubleSpinBox::valueChanged, this, applyAnim);

	// Effects.
	l->addWidget(section(T("Effets du clip")));
	m_fxList = new QListWidget;
	m_fxList->setMaximumHeight(130);
	l->addWidget(m_fxList);
	auto *fxRow = new QHBoxLayout;
	m_fxAmount = slider(0, 100, 50);
	auto *fxDel = pill(T("Retirer"));
	fxRow->addWidget(new QLabel(T("Dosage")));
	fxRow->addWidget(m_fxAmount, 1);
	fxRow->addWidget(fxDel);
	l->addLayout(fxRow);
	connect(m_fxList, &QListWidget::currentRowChanged, this, [this](int row) {
		Clip *c = sel();
		if (!c || row < 0 || row >= c->effects.size())
			return;
		m_syncing = true;
		m_fxAmount->setValue(int(c->effects[row].amount * 100));
		m_syncing = false;
	});
	connect(m_fxAmount, &QSlider::valueChanged, this, [this](int v) {
		if (m_syncing)
			return;
		Clip *c = sel();
		const int row = m_fxList->currentRow();
		if (!c || row < 0 || row >= c->effects.size())
			return;
		snapshot();
		sel()->effects[row].amount = v / 100.0;
		changed(false);
	});
	connect(fxDel, &QPushButton::clicked, this, [this] {
		Clip *c = sel();
		const int row = m_fxList->currentRow();
		if (!c || row < 0 || row >= c->effects.size())
			return;
		snapshot();
		sel()->effects.removeAt(row);
		changed(false);
		refreshInspector();
	});
	l->addStretch();
	m_inspStack->addWidget(scrollWrap(w));
	return m_inspStack;
}

// --- Couleur page -------------------------------------------------------------------------------

QWidget *StudioMontage::buildColorPanel()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	l->addWidget(section(T("Looks cinéma")));
	m_looks = new QListWidget;
	m_looks->setViewMode(QListView::IconMode);
	m_looks->setIconSize(QSize(136, 76));
	m_looks->setGridSize(QSize(146, 104));
	m_looks->setResizeMode(QListView::Adjust);
	m_looks->setMovement(QListView::Static);
	m_looks->setWordWrap(true);
	l->addWidget(m_looks, 1);
	l->addWidget(new QLabel(T("Dosage du look")));
	m_lookAmount = slider(0, 100, 100);
	l->addWidget(m_lookAmount);
	auto *sh = new QHBoxLayout;
	sh->addWidget(section(T("Scopes")));
	auto *scopeMode = new QComboBox;
	scopeMode->setObjectName("scopeMode");
	scopeMode->addItem(T("Forme d'onde"), 0);
	scopeMode->addItem(T("Parade RVB"), 1);
	scopeMode->addItem(T("Vecteurscope"), 2);
	scopeMode->addItem(T("Histogramme"), 3);
	sh->addWidget(scopeMode, 1);
	l->addLayout(sh);
	m_scope = new ScopeView;
	m_scope->setMinimumHeight(170);
	l->addWidget(m_scope);
	connect(scopeMode, &QComboBox::currentIndexChanged, this, [this, scopeMode] { m_scope->setMode(scopeMode->currentData().toInt()); });
	connect(m_looks, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		sel()->grade.look = it->data(Qt::UserRole).toString();
		changed(false);
		refreshColor();
	});
	connect(m_lookAmount, &QSlider::valueChanged, this, [this](int v) {
		if (m_syncing || !sel())
			return;
		snapshot();
		sel()->grade.lookAmount = v / 100.0;
		changed(false);
	});
	return w;
}

QWidget *StudioMontage::buildColorNodes()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	auto *cmp = new QHBoxLayout;
	cmp->addWidget(new QLabel(T("Voir")));
	m_compare = new QComboBox;
	m_compare->addItem(T("Résultat"), 1);
	m_compare->addItem(T("Avant"), 2);
	m_compare->addItem(T("Avant | Après"), 4);
	m_compare->addItem(T("Masque de la fenêtre"), 3);
	m_compare->addItem(T("Sélection du qualificateur"), 5);
	m_compare->addItem(T("Programme complet"), 0);
	cmp->addWidget(m_compare, 1);
	l->addLayout(cmp);
	connect(m_compare, &QComboBox::currentIndexChanged, this, [this] { requestFrame(); });

	// The node chain, as in DaVinci.
	l->addWidget(section(T("Nœuds")));
	auto *nodes = new QGridLayout;
	m_nodeGroup = new QButtonGroup(this);
	const QStringList names = {T("1 Conversion"), T("2 Primaires"), T("3 Roues"), T("4 Look"), T("5 Fenêtre"), T("6 Finition"),
				   T("7 Courbes"), T("8 Qualificateur")};
	for (int i = 0; i < names.size(); ++i) {
		auto *b = pill(names[i], "tab");
		b->setCheckable(true);
		m_nodeGroup->addButton(b, i);
		nodes->addWidget(b, i / 3, i % 3);
	}
	l->addLayout(nodes);
	m_nodeStack = new QStackedWidget;
	l->addWidget(m_nodeStack, 1);
	connect(m_nodeGroup, &QButtonGroup::idClicked, m_nodeStack, &QStackedWidget::setCurrentIndex);
	connect(m_nodeGroup, &QButtonGroup::idClicked, this, [this](int id) {
		Q_UNUSED(id);
		syncWindowView();
		if (id != 7 && m_pickBtn && m_pickBtn->isChecked())
			m_pickBtn->setChecked(false);
	});

	auto pushGrade = [this] {
		if (m_syncing)
			return;
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		c = sel();
		Grade &g = c->grade;
		g.exposure = m_prim[0]->value() / 100.0 * 2;
		g.contrast = m_prim[1]->value() / 100.0;
		g.saturation = m_prim[2]->value() / 100.0;
		g.temperature = m_prim[3]->value() / 100.0;
		g.tint = m_prim[4]->value() / 100.0;
		m_wheels[0]->rgb(g.lift);
		m_wheels[1]->rgb(g.gamma);
		m_wheels[2]->rgb(g.gain);
		g.finish = m_finish->value() / 100.0;
		changed(false);
	};

	// 1 Conversion.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		pl->addWidget(hint(T("Entrée Rec.709 de la caméra → lumière de scène → Log StudioSpace (courbe type LogC). Tout l'étalonnage se fait dans cet espace large, puis une émulation de tirage film ramène en Rec.709 pour la diffusion.")));
		m_nodeInfo = hint(QString());
		pl->addWidget(m_nodeInfo);
		pl->addStretch();
		m_nodeStack->addWidget(p);
	}
	// 2 Primaries.
	{
		auto *p = new QWidget;
		auto *pl = new QFormLayout(p);
		const char *n[5] = {"Exposition", "Contraste", "Saturation", "Température", "Teinte"};
		for (int i = 0; i < 5; ++i) {
			m_prim[i] = slider(-100, 100, 0);
			pl->addRow(T(n[i]), m_prim[i]);
			connect(m_prim[i], &QSlider::valueChanged, this, pushGrade);
		}
		pl->addRow(hint(T("Double-clique sur une roue pour la remettre à zéro.")));
		m_nodeStack->addWidget(p);
	}
	// 3 Wheels.
	{
		auto *p = new QWidget;
		auto *pl = new QHBoxLayout(p);
		pl->setContentsMargins(0, 0, 0, 0);
		const char *n[3] = {"Ombres", "Tons moyens", "Lumières"};
		for (int i = 0; i < 3; ++i) {
			m_wheels[i] = new ColorWheel(T(n[i]));
			pl->addWidget(m_wheels[i]);
			connect(m_wheels[i], &ColorWheel::changed, this, pushGrade);
		}
		m_nodeStack->addWidget(p);
	}
	// 4 Look.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		pl->addWidget(hint(T("Choisis un look dans la galerie à gauche et règle son dosage. Les 14 looks aventure : courbes teinte/saturation, protection de la peau, rendu pellicule.")));
		auto *none = pill(T("Retirer le look"));
		pl->addWidget(none);
		pl->addStretch();
		connect(none, &QPushButton::clicked, this, [this] {
			if (!sel())
				return;
			snapshot();
			sel()->grade.look.clear();
			changed(false);
			refreshColor();
		});
		m_nodeStack->addWidget(p);
	}
	// 5 Window.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		auto *shapes = new QHBoxLayout;
		m_shapes = new QButtonGroup(this);
		const QStringList ids = {"", "ellipse", "rectangle", "degrade"};
		const QStringList labels = {T("Aucune"), T("Ellipse"), T("Rectangle"), T("Dégradé")};
		for (int i = 0; i < ids.size(); ++i) {
			auto *b = pill(labels[i]);
			b->setCheckable(true);
			b->setProperty("shape", ids[i]);
			m_shapes->addButton(b, i);
			shapes->addWidget(b);
		}
		pl->addLayout(shapes);
		auto *f = new QFormLayout;
		const char *n[6] = {"Douceur", "Angle", "Exposition", "Saturation", "Chaleur", "Flou"};
		const int mins[6] = {0, -180, -100, -100, -100, 0}, maxs[6] = {100, 180, 100, 100, 100, 100};
		for (int i = 0; i < 6; ++i) {
			m_win[i] = slider(mins[i], maxs[i], 0);
			f->addRow(T(n[i]), m_win[i]);
		}
		pl->addLayout(f);
		m_winInvert = new QCheckBox(T("Inverser (corriger autour de la forme)"));
		pl->addWidget(m_winInvert);
		pl->addWidget(hint(T("Déplace la forme dans l'image, tire le petit carré pour la taille. Exemples : ellipse inversée + exposition basse = vignette sur mesure ; dégradé en haut + exposition basse = ciel plus dense ; ellipse + flou inversé = arrière-plan flou.")));
		// Tracking: the shape follows a face or an object.
		auto *tr = new QHBoxLayout;
		auto *back = pill(T("◀ Suivre"));
		auto *fwd = pill(T("Suivre ▶"));
		auto *clr = pill(T("Effacer le suivi"));
		back->setToolTip(T("La forme suit ce qu'elle entoure, de la tête de lecture vers le début du clip."));
		fwd->setToolTip(T("La forme suit ce qu'elle entoure, de la tête de lecture jusqu'à la fin du clip."));
		tr->addWidget(back);
		tr->addWidget(fwd);
		tr->addWidget(clr);
		pl->addLayout(tr);
		m_trackInfo = hint(QString());
		pl->addWidget(m_trackInfo);
		connect(back, &QPushButton::clicked, this, [this] { trackSelected(-1); });
		connect(fwd, &QPushButton::clicked, this, [this] { trackSelected(1); });
		connect(clr, &QPushButton::clicked, this, [this] {
			if (!sel() || sel()->window.track.isEmpty())
				return;
			snapshot();
			Window &w = sel()->window;
			const Window here = w.at(m_ms - sel()->start);
			w.cx = here.cx;
			w.cy = here.cy;
			w.track.clear();
			changed(false);
			refreshColor();
		});
		pl->addStretch();
		auto pushWindow = [this] {
			if (m_syncing)
				return;
			Clip *c = sel();
			if (!c)
				return;
			snapshot();
			Window &w = sel()->window;
			w.shape = m_shapes->checkedButton() ? m_shapes->checkedButton()->property("shape").toString() : QString();
			w.feather = m_win[0]->value() / 100.0;
			w.angle = m_win[1]->value();
			w.exposure = m_win[2]->value() / 100.0;
			w.saturation = m_win[3]->value() / 100.0;
			w.warmth = m_win[4]->value() / 100.0;
			w.blur = m_win[5]->value() / 100.0;
			w.invert = m_winInvert->isChecked();
			syncWindowView();
			changed(false);
		};
		connect(m_shapes, &QButtonGroup::idClicked, this, pushWindow);
		for (QSlider *s : {m_win[0], m_win[1], m_win[2], m_win[3], m_win[4], m_win[5]})
			connect(s, &QSlider::valueChanged, this, pushWindow);
		connect(m_winInvert, &QCheckBox::toggled, this, pushWindow);
		m_nodeStack->addWidget(p);
	}
	// 6 Finish.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		pl->addWidget(hint(T("Finitions du look : ciel dégradé, lumière douce sur le visage, vignette, halo autour des lumières (halation), bloom et grain de film.")));
		pl->addWidget(new QLabel(T("Force des finitions")));
		m_finish = slider(0, 150, 100);
		pl->addWidget(m_finish);
		pl->addStretch();
		connect(m_finish, &QSlider::valueChanged, this, pushGrade);
		m_nodeStack->addWidget(p);
	}
	// 7 Curves.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		auto *chs = new QHBoxLayout;
		auto *chGroup = new QButtonGroup(p);
		const QStringList chNames = {T("Tout"), T("Rouge"), T("Vert"), T("Bleu")};
		for (int i = 0; i < 4; ++i) {
			auto *b = pill(chNames[i], "tab");
			b->setCheckable(true);
			b->setChecked(i == 0);
			chGroup->addButton(b, i);
			chs->addWidget(b);
		}
		pl->addLayout(chs);
		m_curves = new CurveEditor;
		pl->addWidget(m_curves, 1);
		auto *cr = new QHBoxLayout;
		auto *sCurve = pill(T("Courbe en S"));
		auto *flat = pill(T("Remettre droite"));
		cr->addWidget(sCurve);
		cr->addWidget(flat);
		pl->addLayout(cr);
		pl->addWidget(hint(T("Clique pour poser un point, glisse-le ; double-clic pour l'enlever. Courbe en S = plus de contraste en gardant les détails.")));
		connect(chGroup, &QButtonGroup::idClicked, m_curves, &CurveEditor::setChannel);
		auto pushCurves = [this] {
			if (m_syncing || !sel())
				return;
			snapshot();
			for (int k = 0; k < 4; ++k)
				sel()->grade.curves[k] = m_curves->curve(k);
			changed(false);
		};
		connect(m_curves, &CurveEditor::changed, this, pushCurves);
		connect(sCurve, &QPushButton::clicked, this, [this, pushCurves] {
			QVector<QPointF> c[4];
			for (int k = 0; k < 4; ++k)
				c[k] = m_curves->curve(k);
			c[m_curves->channel()] = {QPointF(0.25, 0.20), QPointF(0.75, 0.81)};
			m_curves->setCurves(c);
			pushCurves();
		});
		connect(flat, &QPushButton::clicked, this, [this, pushCurves] {
			QVector<QPointF> c[4];
			for (int k = 0; k < 4; ++k)
				c[k] = m_curves->curve(k);
			c[m_curves->channel()].clear();
			m_curves->setCurves(c);
			pushCurves();
		});
		m_nodeStack->addWidget(p);
	}
	// 8 Qualifier.
	{
		auto *p = new QWidget;
		auto *pl = new QVBoxLayout(p);
		m_qualOn = new QCheckBox(T("Isoler une couleur (peau, ciel, maillot…)"));
		pl->addWidget(m_qualOn);
		m_pickBtn = pill(T("Pipette : clique la couleur dans l'image"));
		m_pickBtn->setCheckable(true);
		pl->addWidget(m_pickBtn);
		auto *f = new QFormLayout;
		const char *n[11] = {"Teinte", "Largeur", "Saturation min", "Saturation max", "Lumière min", "Lumière max", "Douceur",
				     "Exposition", "Saturation", "Décalage de teinte", "Chaleur"};
		const int mins[11] = {0, 2, 0, 0, 0, 0, 0, -100, -100, -100, -100};
		const int maxs[11] = {360, 90, 100, 100, 100, 100, 100, 100, 100, 100, 100};
		for (int i = 0; i < 11; ++i) {
			m_qual[i] = slider(mins[i], maxs[i], 0);
			if (i == 7)
				f->addRow(section(T("Correction dans la sélection")));
			f->addRow(T(n[i]), m_qual[i]);
		}
		pl->addLayout(f);
		m_qualInvert = new QCheckBox(T("Inverser (tout sauf cette couleur)"));
		pl->addWidget(m_qualInvert);
		pl->addWidget(hint(T("« Voir → Sélection du qualificateur » montre ce qui est pris en couleur, le reste en gris. Exemple : la peau, puis chaleur + un peu d'exposition.")));
		pl->addStretch();
		auto pushQual = [this] {
			if (m_syncing || !sel())
				return;
			snapshot();
			Qualifier &q = sel()->qualifier;
			q.on = m_qualOn->isChecked();
			q.hue = m_qual[0]->value();
			q.hueWidth = m_qual[1]->value();
			q.satMin = m_qual[2]->value() / 100.0;
			q.satMax = m_qual[3]->value() / 100.0;
			q.lumMin = m_qual[4]->value() / 100.0;
			q.lumMax = m_qual[5]->value() / 100.0;
			q.softness = m_qual[6]->value() / 100.0;
			q.exposure = m_qual[7]->value() / 100.0;
			q.saturation = m_qual[8]->value() / 100.0;
			q.hueShift = m_qual[9]->value() / 100.0;
			q.warmth = m_qual[10]->value() / 100.0;
			q.invert = m_qualInvert->isChecked();
			changed(false);
		};
		connect(m_qualOn, &QCheckBox::toggled, this, pushQual);
		connect(m_qualInvert, &QCheckBox::toggled, this, pushQual);
		for (QSlider *sl : m_qual)
			connect(sl, &QSlider::valueChanged, this, pushQual);
		connect(m_pickBtn, &QPushButton::toggled, this, [this](bool on) {
			m_pickFor = on ? 1 : 0;
			m_viewer->setPicking(on);
		});
		connect(m_viewer, &StudioViewer::picked, this, [this](QPointF f) {
			const QImage img = m_viewer->image();
			if (m_pickFor != 1 || !sel() || img.isNull())
				return;
			// Average of a small square around the click.
			const int cx = int(f.x() * img.width()), cy = int(f.y() * img.height()), r = std::max(2, img.width() / 200);
			double sr = 0, sg = 0, sb = 0;
			int n = 0;
			for (int y = cy - r; y <= cy + r; ++y)
				for (int x = cx - r; x <= cx + r; ++x)
					if (img.rect().contains(x, y)) {
						const QRgb px = img.pixel(x, y);
						sr += qRed(px), sg += qGreen(px), sb += qBlue(px), ++n;
					}
			if (!n)
				return;
			const QColor col = QColor::fromRgbF(float(sr / n / 255), float(sg / n / 255), float(sb / n / 255));
			const double h = std::max(0.0f, col.hslHueF()) * 360, s = col.hslSaturationF(), l = col.lightnessF();
			snapshot();
			Qualifier &q = sel()->qualifier;
			q.on = true;
			q.hue = h;
			q.hueWidth = 16;
			q.satMin = std::max(0.0, s - 0.25);
			q.satMax = std::min(1.0, s + 0.3);
			q.lumMin = std::max(0.0, l - 0.3);
			q.lumMax = std::min(1.0, l + 0.3);
			m_pickBtn->setChecked(false);
			m_compare->setCurrentIndex(m_compare->findData(5));
			changed(false);
			refreshColor();
		});
		m_nodeStack->addWidget(p);
	}
	m_nodeGroup->button(3)->setChecked(true);
	m_nodeStack->setCurrentIndex(3);

	auto *row = new QGridLayout;
	auto *copy = pill(T("Copier l'étalonnage"));
	auto *paste = pill(T("Coller"));
	auto *all = pill(T("Appliquer à tous les clips"));
	auto *reset = pill(T("Tout remettre à zéro"));
	row->addWidget(copy, 0, 0);
	row->addWidget(paste, 0, 1);
	row->addWidget(all, 1, 0);
	row->addWidget(reset, 1, 1);
	auto *match = pill(T("Égaliser avec… (shot match)"));
	match->setToolTip(T("Le clip prend les couleurs et la lumière d'un autre plan : idéal quand deux caméras ne rendent pas pareil."));
	row->addWidget(match, 2, 0, 1, 2);
	l->addLayout(row);
	connect(match, &QPushButton::clicked, this, [this, match] {
		const Clip *c = sel();
		if (!c)
			return;
		QMenu menu(this);
		for (const Clip &o : std::as_const(m_p.clips)) {
			if (o.id == c->id || !isVideoTrack(o.track) || (o.kind != "media" && o.kind != "sequence"))
				continue;
			QString name;
			if (o.kind == "sequence")
				name = QStringLiteral("⧉ ") + m_p.timelineNameOf(o.sequence);
			else if (o.multicam)
				name = m_p.angleName(o.mediaId);
			else if (const Media *m = m_p.mediaById(o.mediaId))
				name = m->name();
			QAction *a = menu.addAction(QString("%1  ·  %2").arg(tc(o.start, m_p.fps).mid(3, 5), name));
			a->setData(o.id);
		}
		if (menu.isEmpty())
			return;
		if (QAction *got = menu.exec(match->mapToGlobal(QPoint(0, match->height()))))
			matchShotTo(got->data().toString());
	});
	connect(copy, &QPushButton::clicked, this, [this] {
		if (Clip *c = sel()) {
			m_gradeClipboard = c->grade;
			m_hasClipboard = true;
			m_status->setText(T("Étalonnage copié."));
		}
	});
	connect(paste, &QPushButton::clicked, this, [this] {
		if (!m_hasClipboard || !sel())
			return;
		snapshot();
		sel()->grade = m_gradeClipboard;
		changed(false);
		refreshColor();
	});
	connect(all, &QPushButton::clicked, this, [this] {
		Clip *c = sel();
		if (!c)
			return;
		snapshot();
		const Grade g = sel()->grade;
		for (Clip &o : m_p.clips)
			if (o.kind == "media" && isVideoTrack(o.track))
				o.grade = g;
		changed(false);
	});
	connect(reset, &QPushButton::clicked, this, [this] {
		if (!sel())
			return;
		snapshot();
		sel()->grade = Grade();
		sel()->window = Window();
		sel()->qualifier = Qualifier();
		changed(false);
		refreshColor();
	});
	return w;
}

void StudioMontage::refreshLooks()
{
	if (!m_looks)
		return;
	m_looks->clear();
	const Clip *c = sel();
	QImage base;
	if (c && (c->kind == "media" || c->kind == "sequence") && isVideoTrack(c->track)) {
		Renderer r;
		Clip raw = *c;
		raw.grade = Grade();
		const qint64 at = std::clamp(m_ms, c->start, c->end() - 1);
		base = r.clipFrame(m_p, raw, at, 160, 90, true);
	}
	auto add = [&](const QString &id, const QString &name) {
		QImage img = base;
		if (!img.isNull() && !id.isEmpty()) {
			Grade g;
			g.look = id;
			Renderer::applyGrade(img, g);
		}
		if (img.isNull()) {
			img = QImage(160, 90, QImage::Format_RGB32);
			img.fill(QColor("#0D1846"));
		}
		auto *it = new QListWidgetItem(QIcon(QPixmap::fromImage(img)), name);
		it->setData(Qt::UserRole, id);
		it->setToolTip(id.isEmpty() ? QString() : cinelut::nodesOf(id).join("\n"));
		m_looks->addItem(it);
		if (c && c->grade.look == id)
			m_looks->setCurrentItem(it);
	};
	add(QString(), T("Aucun"));
	for (const cinelut::Look &l : cinelut::looks())
		add(l.id, T(l.name));
}

// --- Son & Export pages -------------------------------------------------------------------------

QWidget *StudioMontage::buildSoundPanel()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->addWidget(section(T("Mixeur")));
	l->addWidget(hint(T("Une tranche par piste son. « Voix » fait baisser les pistes « Musique » quand quelqu'un parle.")));
	auto *strips = new QWidget;
	m_mixerLay = new QVBoxLayout(strips);
	m_mixerLay->setContentsMargins(0, 0, 0, 0);
	m_mixerLay->setSpacing(8);
	l->addWidget(strips);

	// Master.
	m_masterBox = new QFrame;
	m_masterBox->setObjectName("mixStrip");
	auto *ml = new QVBoxLayout(m_masterBox);
	auto *mt = new QLabel(T("Master"));
	mt->setStyleSheet("font-family: 'Sora'; font-weight: 700; color: #ffffff;");
	ml->addWidget(mt);
	auto *mL = new MeterBar, *mR = new MeterBar;
	mL->setObjectName("masterL");
	mR->setObjectName("masterR");
	ml->addWidget(mL);
	ml->addWidget(mR);
	auto *duck = new QCheckBox(T("Baisser la musique quand on parle"));
	duck->setObjectName("duck");
	ml->addWidget(duck);
	auto *duckRow = new QFormLayout;
	QSlider *duckDb = slider(3, 24, 12);
	duckDb->setObjectName("duckDb");
	duckRow->addRow(T("De combien"), duckDb);
	auto *target = new QComboBox;
	target->setObjectName("target");
	target->addItem(T("−14 LUFS · YouTube, Spotify, Instagram"), -14.0);
	target->addItem(T("−16 LUFS · Podcasts (Apple)"), -16.0);
	target->addItem(T("−23 LUFS · Télévision (EBU R128)"), -23.0);
	duckRow->addRow(T("Volume final"), target);
	ml->addLayout(duckRow);
	auto *norm = new QCheckBox(T("Ajuster le film à ce volume à l'export"));
	norm->setObjectName("normalize");
	ml->addWidget(norm);
	auto *mrow = new QHBoxLayout;
	auto *measure = pill(T("Mesurer le film"));
	auto *applyNow = pill(T("Appliquer à l'écoute"));
	mrow->addWidget(measure, 1);
	mrow->addWidget(applyNow, 1);
	ml->addLayout(mrow);
	m_loudInfo = hint(T("Le volume se mesure comme YouTube et Spotify (LUFS)."));
	ml->addWidget(m_loudInfo);
	l->addWidget(m_masterBox);
	l->addStretch();
	auto pushMaster = [this, duck, duckDb, target, norm] {
		if (m_syncing)
			return;
		snapshot();
		m_p.master.duck = duck->isChecked();
		m_p.master.duckDb = -duckDb->value();
		m_p.master.target = target->currentData().toDouble();
		m_p.master.normalize = norm->isChecked();
		changed(false);
	};
	connect(duck, &QCheckBox::toggled, this, pushMaster);
	connect(duckDb, &QSlider::valueChanged, this, pushMaster);
	connect(target, &QComboBox::currentIndexChanged, this, pushMaster);
	connect(norm, &QCheckBox::toggled, this, pushMaster);
	connect(measure, &QPushButton::clicked, this, [this] { measureFilm(); });
	connect(applyNow, &QPushButton::clicked, this, [this] {
		if (m_measuredLufs == 0)
			measureFilm();
		if (m_measuredLufs <= -60)
			return;
		snapshot();
		m_p.master.gainDb = std::clamp(m_p.master.target - m_measuredLufs, -20.0, 20.0);
		changed(false);
		m_loudInfo->setText(T("Film : %1 LUFS. Gain du master : %2 dB, l'écoute est au volume final.")
					    .arg(m_measuredLufs, 0, 'f', 1)
					    .arg(m_p.master.gainDb, 0, 'f', 1));
	});
	if (!m_meterTimer) {
		m_meterTimer = new QTimer(this);
		m_meterTimer->setInterval(50);
		connect(m_meterTimer, &QTimer::timeout, this, [this] { tickMeters(); });
		m_meterTimer->start();
	}
	return scrollWrap(w);
}

void StudioMontage::refreshMixer()
{
	if (!m_mixerLay)
		return;
	const int n = std::max(1, m_p.audioTracks);
	if (m_strips.size() != n) {
		for (QWidget *s : std::as_const(m_strips))
			s->deleteLater();
		m_strips.clear();
		for (int i = 0; i < n; ++i) {
			const int t = kA1 + i;
			auto *st = new MixStrip;
			st->track = t;
			st->setObjectName("mixStrip");
			auto *sl = new QVBoxLayout(st);
			sl->setSpacing(4);
			auto *top = new QHBoxLayout;
			st->name = new QLabel(trackName(t));
			st->name->setStyleSheet("font-family: 'Sora'; font-weight: 700; color: #ffffff; min-width: 26px;");
			st->role = new QComboBox;
			st->role->addItem(T("Voix"), "voix");
			st->role->addItem(T("Musique"), "musique");
			st->role->addItem(T("Effets"), "effets");
			st->mute = pill(QStringLiteral("M"));
			st->solo = pill(QStringLiteral("S"));
			st->mute->setCheckable(true);
			st->solo->setCheckable(true);
			st->mute->setToolTip(T("Muet"));
			st->solo->setToolTip(T("Solo : écouter cette piste seule"));
			st->mute->setFixedWidth(34);
			st->solo->setFixedWidth(34);
			top->addWidget(st->name);
			top->addWidget(st->role, 1);
			top->addWidget(st->mute);
			top->addWidget(st->solo);
			sl->addLayout(top);
			st->meter = new MeterBar;
			sl->addWidget(st->meter);
			auto *f = new QFormLayout;
			f->setVerticalSpacing(3);
			st->gain = slider(-120, 24, 0); // half dB
			st->gainLbl = new QLabel;
			st->gainLbl->setStyleSheet("color: #C9D3FF; min-width: 52px;");
			auto *gr = new QHBoxLayout;
			gr->addWidget(st->gain, 1);
			gr->addWidget(st->gainLbl);
			f->addRow(T("Volume"), gr);
			st->pan = slider(-100, 100, 0);
			f->addRow(T("Gauche · droite"), st->pan);
			sl->addLayout(f);
			st->fxBtn = pill(T("Égaliseur, compresseur, débruitage ▾"));
			st->fxBtn->setCheckable(true);
			sl->addWidget(st->fxBtn);
			st->fx = new FxEditor(false);
			st->fx->setVisible(false);
			sl->addWidget(st->fx);
			connect(st->fxBtn, &QPushButton::toggled, st->fx, &QWidget::setVisible);
			auto push = [this, st] {
				if (m_syncing)
					return;
				snapshot();
				TrackMix &tm = m_p.mixer[st->track];
				tm.gainDb = st->gain->value() / 2.0;
				tm.pan = st->pan->value() / 100.0;
				tm.mute = st->mute->isChecked();
				tm.solo = st->solo->isChecked();
				tm.role = st->role->currentData().toString();
				st->gainLbl->setText(tm.gainDb <= -60 ? T("coupé") : QString("%1 dB").arg(tm.gainDb, 0, 'f', 1));
				changed(false);
			};
			connect(st->gain, &QSlider::valueChanged, this, push);
			connect(st->pan, &QSlider::valueChanged, this, push);
			connect(st->mute, &QPushButton::toggled, this, push);
			connect(st->solo, &QPushButton::toggled, this, push);
			connect(st->role, &QComboBox::currentIndexChanged, this, push);
			st->fx->changed = [this, st](const AudioFx &f) {
				snapshot();
				m_p.mixer[st->track].fx = f;
				changed(false);
			};
			m_mixerLay->addWidget(st);
			m_strips.push_back(st);
		}
	}
	m_syncing = true;
	for (QWidget *w : std::as_const(m_strips)) {
		auto *st = static_cast<MixStrip *>(w);
		const TrackMix tm = m_p.trackMix(st->track);
		st->gain->setValue(int(std::lround(tm.gainDb * 2)));
		st->gainLbl->setText(tm.gainDb <= -60 ? T("coupé") : QString("%1 dB").arg(tm.gainDb, 0, 'f', 1));
		st->pan->setValue(int(std::lround(tm.pan * 100)));
		st->mute->setChecked(tm.mute);
		st->solo->setChecked(tm.solo);
		st->role->setCurrentIndex(std::max(0, st->role->findData(m_p.trackRole(st->track))));
		st->fx->set(tm.fx);
		if (!tm.fx.isNeutral())
			st->fxBtn->setText(T("Égaliseur, compresseur, débruitage ● ▾"));
	}
	if (m_masterBox) {
		m_masterBox->findChild<QCheckBox *>("duck")->setChecked(m_p.master.duck);
		m_masterBox->findChild<QSlider *>("duckDb")->setValue(int(std::lround(-m_p.master.duckDb)));
		auto *target = m_masterBox->findChild<QComboBox *>("target");
		target->setCurrentIndex(std::max(0, target->findData(m_p.master.target)));
		m_masterBox->findChild<QCheckBox *>("normalize")->setChecked(m_p.master.normalize);
	}
	m_syncing = false;
}

void StudioMontage::measureFilm()
{
	QProgressDialog dlg(T("Mesure du volume du film…"), T("Annuler"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(400);
	double peak = 0;
	const double lufs = measureLoudness(m_p, &peak, [&](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	dlg.setValue(1000);
	m_measuredLufs = lufs;
	if (lufs <= -60) {
		m_loudInfo->setText(T("Le film n'a pas encore de son."));
		return;
	}
	const double gain = std::clamp(m_p.master.target - lufs, -20.0, 20.0);
	m_loudInfo->setText(T("Film : %1 LUFS, crête %2 dB. Pour %3 LUFS : %4 dB, fait tout seul à l'export si la case est cochée.")
				    .arg(lufs, 0, 'f', 1)
				    .arg(peak > 0 ? 20 * std::log10(peak) : -90.0, 0, 'f', 1)
				    .arg(m_p.master.target, 0, 'f', 0)
				    .arg(gain > 0 ? QString("+%1").arg(gain, 0, 'f', 1) : QString::number(gain, 'f', 1)));
}

void StudioMontage::tickMeters()
{
	if (m_page != 3 || !m_audio)
		return;
	const bool on = (m_playing && m_audio->ok) || m_metersDemo;
	for (QWidget *w : std::as_const(m_strips)) {
		auto *st = static_cast<MixStrip *>(w);
		st->meter->setLevel(on ? m_audio->mix.trackPeak(st->track) : 0.f);
	}
	if (m_masterBox) {
		m_masterBox->findChild<MeterBar *>("masterL")->setLevel(on ? m_audio->mix.masterPeak(0) : 0.f);
		m_masterBox->findChild<MeterBar *>("masterR")->setLevel(on ? m_audio->mix.masterPeak(1) : 0.f);
	}
}

QWidget *StudioMontage::buildExportPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->addWidget(section(T("Format")));
	auto *frw = new QGridLayout;
	m_fmt = new QButtonGroup(this);
	const QStringList fmts = Project::formats();
	const QStringList fmtNames = {T("16:9 YouTube"), T("9:16 Reels / TikTok"), T("1:1 carré"), T("4:5 Instagram")};
	for (int i = 0; i < fmts.size(); ++i) {
		auto *b = pill(fmtNames[i]);
		b->setCheckable(true);
		b->setProperty("fmt", fmts[i]);
		m_fmt->addButton(b, i);
		frw->addWidget(b, i / 2, i % 2);
	}
	l->addLayout(frw);
	l->addWidget(section(T("Qualité")));
	auto *qr = new QGridLayout;
	m_quality = new QButtonGroup(this);
	const int sizes[4] = {720, 1080, 1440, 2160};
	const char *qn[4] = {"720p", "1080p (HD)", "1440p (2K)", "2160p (4K)"};
	for (int i = 0; i < 4; ++i) {
		auto *b = pill(QString::fromUtf8(qn[i]));
		b->setCheckable(true);
		b->setProperty("size", sizes[i]);
		m_quality->addButton(b, i);
		qr->addWidget(b, i / 2, i % 2);
	}
	l->addLayout(qr);
	auto *f = new QFormLayout;
	m_fps = new QComboBox;
	for (double v : {24.0, 25.0, 30.0, 50.0, 60.0})
		m_fps->addItem(QString("%1 i/s").arg(v), v);
	f->addRow(T("Images par seconde"), m_fps);
	m_outName = new QLineEdit;
	f->addRow(T("Nom du fichier"), m_outName);
	m_codec = new QComboBox;
	m_codec->addItem(T("H.264 · lu partout"), "h264");
	m_codec->addItem(T("H.265 · même image, fichier plus léger"), "h265");
	m_codec->addItem(T("ProRes 422 HQ · pour retoucher ailleurs"), "prores");
	f->addRow(T("Fichier"), m_codec);
	l->addLayout(f);
	m_gpu = new QCheckBox(T("Utiliser la carte graphique (plus rapide)"));
	m_gpu->setChecked(true);
	l->addWidget(m_gpu);
	l->addWidget(section(T("Sous-titres")));
	m_burn = new QCheckBox(T("Incruster les sous-titres dans l'image"));
	l->addWidget(m_burn);
	m_subStyle = new QComboBox;
	m_subStyle->addItem(T("Bandeau sombre"), "bandeau");
	m_subStyle->addItem(T("Contour (sans fond)"), "contour");
	l->addWidget(m_subStyle);
	auto *srt = pill(T("Importer des sous-titres (.srt)…"));
	l->addWidget(srt);
	l->addWidget(section(T("Chapitres YouTube")));
	l->addWidget(hint(T("Faits avec les repères « chapitre » (posés en direct ou sur la timeline). Ils sont aussi écrits dans le fichier.")));
	m_chapters = new QPlainTextEdit;
	m_chapters->setReadOnly(true);
	m_chapters->setFixedHeight(110);
	m_chapters->setStyleSheet("QPlainTextEdit { background: #0b1030; color: #E6EBFF; border: 1px solid #22306e; border-radius: 8px; padding: 6px; }");
	l->addWidget(m_chapters);
	auto *copyCh = pill(T("Copier pour la description YouTube"));
	l->addWidget(copyCh);
	connect(copyCh, &QPushButton::clicked, this, [this] {
		QGuiApplication::clipboard()->setText(m_chapters->toPlainText());
		m_exportInfo->setText(T("Chapitres copiés : colle-les dans la description de la vidéo."));
	});
	l->addStretch();

	auto applySettings = [this] {
		if (m_syncing)
			return;
		snapshot();
		const QString fmt = m_fmt->checkedButton() ? m_fmt->checkedButton()->property("fmt").toString() : "16:9";
		const int size = m_quality->checkedButton() ? m_quality->checkedButton()->property("size").toInt() : 1080;
		m_p.setFormat(fmt, size);
		m_p.fps = m_fps->currentData().toDouble();
		m_p.burnSubtitles = m_burn->isChecked();
		m_p.subtitleStyle = m_subStyle->currentData().toString();
		changed(false);
	};
	connect(m_fmt, &QButtonGroup::idClicked, this, applySettings);
	connect(m_quality, &QButtonGroup::idClicked, this, applySettings);
	connect(m_fps, &QComboBox::currentIndexChanged, this, applySettings);
	connect(m_burn, &QCheckBox::toggled, this, applySettings);
	connect(m_subStyle, &QComboBox::currentIndexChanged, this, applySettings);
	connect(srt, &QPushButton::clicked, this, [this] {
		const QString file = QFileDialog::getOpenFileName(this, T("Sous-titres"), QString(), "SubRip (*.srt)");
		if (file.isEmpty())
			return;
		snapshot();
		m_p.subtitles = readSrt(file);
		m_p.burnSubtitles = true;
		changed(false);
	});
	return scrollWrap(w);
}

// --- Behaviour -----------------------------------------------------------------------------------

void StudioMontage::showPage(int page)
{
	m_page = page;
	m_left->setCurrentIndex(page);
	m_right->setCurrentIndex(page);
	m_timelineBox->setVisible(page != 0 && page != 4);
	if (page == 2) {
		refreshLooks();
		refreshColor();
	} else {
		m_viewer->setWindowEdit(nullptr);
	}
	if (page == 3) {
		refreshSound();
		refreshMixer();
	}
	if (page == 4) {
		m_syncing = true;
		for (QAbstractButton *b : m_fmt->buttons())
			b->setChecked(b->property("fmt").toString() == m_p.format);
		const int shortSide = std::min(m_p.width, m_p.height);
		for (QAbstractButton *b : m_quality->buttons())
			b->setChecked(b->property("size").toInt() == shortSide);
		m_fps->setCurrentIndex(std::max(0, m_fps->findData(m_p.fps)));
		m_burn->setChecked(m_p.burnSubtitles);
		m_subStyle->setCurrentIndex(std::max(0, m_subStyle->findData(m_p.subtitleStyle)));
		if (m_outName->text().isEmpty())
			m_outName->setText(m_p.name.isEmpty() ? T("Mon film") : m_p.name);
		refreshChapters();
		m_syncing = false;
		m_exportInfo->setText(T("%1 × %2 · %3 i/s · %4 · %5 sous-titres")
					      .arg(m_p.width)
					      .arg(m_p.height)
					      .arg(m_p.fps)
					      .arg(tc(m_p.duration(), m_p.fps).mid(3, 5))
					      .arg(m_p.subtitles.size()));
	}
	requestFrame();
}

Clip *StudioMontage::sel()
{
	return m_sel.isEmpty() ? nullptr : m_p.clipById(m_sel);
}

void StudioMontage::select(const QString &clipId)
{
	m_sel = clipId;
	refreshInspector();
	if (m_page == 2) {
		refreshLooks();
		refreshColor();
	}
	if (m_page == 3)
		refreshSound();
	m_timeline->update();
	requestFrame();
}

void StudioMontage::setPlayhead(qint64 ms)
{
	m_ms = std::clamp<qint64>(ms, 0, std::max<qint64>(0, m_p.duration()));
	m_time->setText(tc(m_ms, m_p.fps));
	m_timeline->update();
	if (m_playing)
		m_timeline->ensureVisible(m_ms);
	else if (Clip *c = sel(); c && !c->keys.isEmpty())
		refreshInspector(); // values follow the key frames under the playhead
	else
		refreshKeys();
	if (m_page == 2) {
		if (const Clip *c = sel(); c && !c->window.track.isEmpty())
			syncWindowView();
	}
	if (!m_playing && m_page == 3) {
		if (const Clip *a = soundClip(); a && !a->keys.isEmpty())
			refreshSound();
	}
	if (m_textDlg && m_textDlg->isVisible() && m_textView) {
		// The word being said is lit in the text.
		int hot = -1;
		for (int i = 0; i < m_textWords.size() && m_textWords[i].a <= m_ms; ++i)
			hot = i;
		if (hot != m_textHot) {
			m_textHot = hot;
			QList<QTextEdit::ExtraSelection> xs;
			if (hot >= 0) {
				QTextCursor c(m_textView->document());
				for (QTextBlock b = m_textView->document()->begin(); b.isValid(); b = b.next())
					for (auto it = b.begin(); !it.atEnd(); ++it) {
						const QTextFragment fr = it.fragment();
						if (fr.charFormat().property(QTextFormat::UserProperty).toInt() == hot + 1) {
							c.setPosition(fr.position());
							c.setPosition(fr.position() + fr.length(), QTextCursor::KeepAnchor);
						}
					}
				QTextEdit::ExtraSelection x;
				x.cursor = c;
				x.format.setBackground(QColor(42, 91, 215));
				x.format.setForeground(Qt::white);
				xs << x;
				if (m_playing)
					m_textView->setTextCursor(QTextCursor(c.block()));
			}
			m_textView->setExtraSelections(xs);
		}
	}
	requestFrame();
}

void StudioMontage::requestFrame()
{
	const QSize vs = m_viewer->size();
	QSize s = QSize(m_p.width, m_p.height).scaled(vs * m_viewer->devicePixelRatioF(), Qt::KeepAspectRatio);
	// While playing, a lighter picture keeps the motion fluid.
	if (m_playing)
		s = s.boundedTo(QSize(1280, 1280));
	s = s.expandedTo(QSize(64, 36));
	int mode = 0;
	if (m_page == 2 && m_compare && sel() && (sel()->kind == "media" || sel()->kind == "sequence"))
		mode = m_compare->currentData().toInt();
	m_viewer->setCanvas(QSize(m_p.width, m_p.height));
	m_worker->request(m_p, m_ms, s, mode, m_sel);
}

void StudioMontage::tick()
{
	if (!m_playing)
		return;
	qint64 ms = m_audio && m_audio->ok && m_audio->playing ? m_audio->positionMs() : m_playStartMs + m_clock->elapsed();
	if (ms >= m_p.duration()) {
		stopPlay();
		ms = m_p.duration();
	}
	setPlayhead(ms);
}

void StudioMontage::togglePlay()
{
	if (m_playing) {
		stopPlay();
		return;
	}
	if (m_ms >= m_p.duration() - 50)
		m_ms = 0;
	m_playing = true;
	m_playStartMs = m_ms;
	m_clock->start();
	m_audio->start(m_p, m_ms);
	m_playBtn->setText(QStringLiteral("❚❚"));
	m_timer->start();
}

void StudioMontage::stopPlay()
{
	m_playing = false;
	m_timer->stop();
	m_audio->stop();
	m_playBtn->setText(QStringLiteral("▶"));
	requestFrame();
}

void StudioMontage::snapshot()
{
	static QElapsedTimer last;
	// Several changes in a row (a slider drag) make one undo step.
	if (last.isValid() && last.elapsed() < 700 && !m_undo.isEmpty()) {
		last.restart();
		return;
	}
	last.restart();
	m_undo.push_back(m_p);
	if (m_undo.size() > 100)
		m_undo.removeFirst();
	m_redo.clear();
}

void StudioMontage::undo()
{
	if (m_undo.isEmpty())
		return;
	m_redo.push_back(m_p);
	m_p = m_undo.takeLast();
	changed();
}

void StudioMontage::redo()
{
	if (m_redo.isEmpty())
		return;
	m_undo.push_back(m_p);
	m_p = m_redo.takeLast();
	changed();
}

void StudioMontage::changed(bool structure)
{
	m_dirty = true;
	if (!m_p.clipById(m_sel))
		m_sel.clear();
	if (m_playing)
		m_audio->start(m_p, m_ms); // the sound follows the change
	m_title->setText((m_p.name.isEmpty() ? T("Sans titre") : m_p.name) +
			 QString("  ·  %1 × %2 · %3 i/s").arg(m_p.width).arg(m_p.height).arg(m_p.fps));
	if (structure) {
		if (m_bin && m_bin->count() != m_p.media.size())
			refreshBin();
		refreshInspector();
	}
	if (m_page == 2 && !m_syncing)
		syncWindowView();
	int clips = 0;
	for (const Clip &c : m_p.clips)
		clips += isVideoTrack(c.track);
	m_status->setText(T("%1 clips · durée %2").arg(clips).arg(tc(m_p.duration(), m_p.fps).mid(3, 5)));
	if (m_refreshBtn)
		m_refreshBtn->setVisible(!m_p.recording.isEmpty());
	m_p.fitTracks();
	refreshTimelineTabs();
	if (m_page == 3 && !m_syncing)
		refreshMixer();
	refreshMoments();
	refreshAi();
	m_time->setText(tc(m_ms, m_p.fps));
	m_timeline->update();
	requestFrame();
}

void StudioMontage::syncWindowView()
{
	Clip *c = sel();
	if (!m_nodeGroup || m_page != 2 || m_nodeGroup->checkedId() != 4 || !c) {
		m_viewer->setWindowEdit(nullptr);
		return;
	}
	if (c->window.track.isEmpty()) {
		m_viewer->setWindowEdit(&c->window);
		return;
	}
	m_winView = c->window.at(m_ms - c->start);
	m_viewer->setWindowEdit(&m_winView);
}

void StudioMontage::analyzeShake()
{
	Clip *c = sel();
	if (!c || (c->kind != "media" && c->kind != "sequence"))
		return;
	QProgressDialog dlg(T("Analyse du tremblement…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(300);
	const Clip copy = *c;
	const QVector<Stabilize::Point> motion = edit::measureShake(m_p, copy, [&dlg](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	if (motion.size() < 2)
		return;
	snapshot();
	Stabilize &st = sel()->stab;
	st.motion = motion;
	st.path = stabilizePath(motion, st.smooth);
	st.on = true;
	changed(false);
	refreshInspector();
	m_status->setText(T("Plan stabilisé."));
}

void StudioMontage::trackSelected(int dir)
{
	Clip *c = sel();
	if (!c || !c->window.active()) {
		m_status->setText(T("Pose d'abord une forme (ellipse ou rectangle) autour de ce qu'il faut suivre."));
		return;
	}
	const qint64 local = std::clamp<qint64>(m_ms - c->start, 0, c->length() - 1);
	QProgressDialog dlg(T("Suivi de la forme…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(300);
	const Clip copy = *c;
	const QVector<Window::TrackPoint> pts = edit::trackWindow(m_p, copy, local, dir, [&dlg](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	snapshot();
	sel()->window.track = pts;
	changed(false);
	refreshColor();
	syncWindowView();
	m_status->setText(T("Suivi fait : %1 positions.").arg(pts.size()));
}

void StudioMontage::matchShotTo(const QString &refId)
{
	Clip *c = sel();
	const Clip *ref = m_p.clipById(refId);
	if (!c || !ref)
		return;
	Renderer r;
	// The reference as it looks (graded); this clip without its previous match.
	const QImage want = r.clipFrame(m_p, *ref, ref->start + ref->length() / 2, 480, 270, true);
	Clip plain = *c;
	for (int k = 0; k < 3; ++k)
		plain.grade.matchGain[k] = 1, plain.grade.matchLift[k] = 0;
	const qint64 at = std::clamp<qint64>(m_ms, c->start, c->end() - 1);
	const QImage have = r.clipFrame(m_p, plain, at, 480, 270, true);
	if (want.isNull() || have.isNull())
		return;
	snapshot();
	c = sel();
	edit::matchShot(have, want, c->grade.matchGain, c->grade.matchLift);
	changed(false);
	refreshColor();
	m_status->setText(T("Couleurs égalisées sur le plan choisi."));
}

void StudioMontage::refreshTimelineTabs()
{
	if (!m_tlTabs)
		return;
	const QVector<Named> list = m_p.timelineList();
	bool same = m_tlTabs->count() == list.size();
	for (int i = 0; same && i < list.size(); ++i)
		same = m_tlTabs->tabData(i).toString() == list[i].id && m_tlTabs->tabText(i) == list[i].name;
	if (!same) {
		const QSignalBlocker b(m_tlTabs);
		while (m_tlTabs->count())
			m_tlTabs->removeTab(0);
		for (const Named &n : list) {
			const int i = m_tlTabs->addTab(n.name);
			m_tlTabs->setTabData(i, n.id);
		}
	}
	for (int i = 0; i < m_tlTabs->count(); ++i)
		if (m_tlTabs->tabData(i).toString() == m_p.timelineId) {
			const QSignalBlocker b(m_tlTabs);
			m_tlTabs->setCurrentIndex(i);
		}
}

void StudioMontage::openTimeline(const QString &id)
{
	if (id == m_p.timelineId || m_p.timelineNameOf(id).isEmpty())
		return;
	snapshot();
	m_p.openTimeline(id);
	m_sel.clear();
	m_ms = std::min(m_ms, m_p.duration());
	changed();
	setPlayhead(m_ms);
	m_status->setText(T("Timeline « %1 »").arg(m_p.timelineName));
}

void StudioMontage::timelineMenu(QWidget *anchor)
{
	QMenu menu(this);
	QAction *fresh = menu.addAction(T("Nouvelle timeline vide"));
	QAction *dup = menu.addAction(T("Dupliquer cette timeline"));
	QAction *ren = menu.addAction(T("Renommer cette timeline…"));
	QAction *del = menu.addAction(T("Supprimer une autre timeline…"));
	del->setEnabled(!m_p.timelines.isEmpty());
	menu.addSeparator();
	const bool range = m_markIn >= 0 && m_markOut > m_markIn;
	QAction *nest = menu.addAction(range ? T("Imbriquer le passage In → Out (Alt+N)") : T("Imbriquer le clip sélectionné (Alt+N)"));
	nest->setEnabled(range || sel());
	QMenu *put = menu.addMenu(T("Mettre une timeline ici (à la tête de lecture, V1)"));
	for (const Named &n : m_p.timelineList()) {
		if (n.id == m_p.timelineId)
			continue;
		QAction *a = put->addAction(n.name);
		a->setData(n.id);
		a->setEnabled(!m_p.wouldLoop(n.id) && m_p.timelineDuration(n.id) > 0);
	}
	put->setEnabled(!put->isEmpty());
	Clip *c = sel();
	QAction *open = nullptr;
	if (c && c->kind == "sequence")
		open = menu.addAction(T("Ouvrir la timeline imbriquée « %1 » (double-clic)").arg(m_p.timelineNameOf(c->sequence)));
	QAction *got = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
	if (!got)
		return;
	if (got == fresh || got == dup) {
		bool ok = false;
		const QString def = got == dup ? T("%1 (copie)").arg(m_p.timelineName) : T("Timeline %1").arg(m_p.timelineList().size() + 1);
		const QString name = QInputDialog::getText(this, T("Nouvelle timeline"), T("Nom"), QLineEdit::Normal, def, &ok);
		if (!ok || name.trimmed().isEmpty())
			return;
		snapshot();
		const QString id = m_p.addTimeline(name.trimmed(), got == dup);
		m_p.openTimeline(id);
		m_sel.clear();
		changed();
		setPlayhead(0);
	} else if (got == ren) {
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Renommer"), T("Nom"), QLineEdit::Normal, m_p.timelineName, &ok);
		if (ok && !name.trimmed().isEmpty()) {
			snapshot();
			m_p.renameTimeline(m_p.timelineId, name);
			changed(false);
		}
	} else if (got == del) {
		QStringList names;
		QStringList ids;
		for (const Timeline &t : std::as_const(m_p.timelines))
			names << t.name, ids << t.id;
		bool ok = false;
		const QString pick = QInputDialog::getItem(this, T("Supprimer une timeline"), T("Timeline"), names, 0, false, &ok);
		if (!ok)
			return;
		snapshot();
		if (!m_p.removeTimeline(ids.value(names.indexOf(pick))))
			m_status->setText(T("Cette timeline est imbriquée dans une autre : retire d'abord ce clip."));
		changed();
	} else if (got == nest) {
		nestSelection();
	} else if (got == open) {
		openTimeline(c->sequence);
	} else if (got->parent() == put) {
		snapshot();
		const QString id = m_p.addSequence(got->data().toString(), 0, -1);
		if (!id.isEmpty()) {
			// At the playhead when there is room, else at the end of V1.
			Clip *n = m_p.clipById(id);
			bool free = true;
			for (const Clip &o : std::as_const(m_p.clips))
				if (o.id != id && o.track == 0 && o.start < m_ms + n->length() && o.end() > m_ms)
					free = false;
			if (free)
				for (Clip &o : m_p.clips)
					if (o.id == id || (!n->link.isEmpty() && o.link == n->link))
						o.start = m_ms;
		}
		select(id);
		changed();
	}
}

void StudioMontage::nestSelection()
{
	qint64 a = m_markIn, b = m_markOut;
	if (!(a >= 0 && b > a)) {
		const Clip *c = sel();
		if (!c)
			return;
		a = c->start;
		b = c->end();
	}
	snapshot();
	const QString id = m_p.nest(a, b, T("Imbriqué %1").arg(m_p.timelines.size() + 1));
	if (id.isEmpty())
		return;
	for (const Clip &c : std::as_const(m_p.clips))
		if (c.kind == "sequence" && c.sequence == id && isVideoTrack(c.track))
			m_sel = c.id;
	m_markIn = m_markOut = -1;
	changed();
	m_status->setText(T("Passage imbriqué : double-clique le clip pour l'ouvrir."));
}

void StudioMontage::tracksMenu(QWidget *anchor)
{
	QMenu menu(this);
	QAction *addV = menu.addAction(T("Ajouter une piste vidéo (V%1)").arg(m_p.videoTracks + 1));
	QAction *addA = menu.addAction(T("Ajouter une piste son (A%1)").arg(m_p.audioTracks + 1));
	menu.addSeparator();
	QAction *rmV = menu.addAction(T("Retirer la piste V%1 si elle est vide").arg(m_p.videoTracks));
	QAction *rmA = menu.addAction(T("Retirer la piste A%1 si elle est vide").arg(m_p.audioTracks));
	rmV->setEnabled(m_p.videoTracks > 1);
	rmA->setEnabled(m_p.audioTracks > 1);
	QAction *got = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
	if (!got)
		return;
	snapshot();
	bool ok = true;
	if (got == addV)
		ok = m_p.addTrack(false);
	else if (got == addA)
		ok = m_p.addTrack(true);
	else if (got == rmV)
		ok = m_p.removeLastTrack(false);
	else if (got == rmA)
		ok = m_p.removeLastTrack(true);
	if (!ok)
		m_status->setText(T("Cette piste n'est pas vide."));
	changed();
}

void StudioMontage::refreshInspector()
{
	Clip *c = sel();
	if (!m_inspStack)
		return;
	m_inspStack->setCurrentIndex(c ? 1 : 0);
	if (!c)
		return;
	m_syncing = true;
	QString title;
	if (c->kind == "media") {
		const Media *m = m_p.mediaById(c->mediaId);
		title = m ? m->name() : QString();
	} else if (c->kind == "sequence") {
		title = QStringLiteral("⧉ ") + m_p.timelineNameOf(c->sequence);
	} else {
		title = c->kind == "intro" ? T("Intro") : c->kind == "titre" ? T("Titre") : T("Fond de couleur");
	}
	m_inspTitle->setText(QString("%1  ·  %2 → %3")
				     .arg(title, tc(c->start, m_p.fps).mid(3), tc(c->end(), m_p.fps).mid(3)));
	auto *textBox = m_inspStack->findChild<QWidget *>("textBox");
	const bool gen = c->kind != "media" && c->kind != "sequence";
	if (textBox)
		textBox->setVisible(gen);
	if (gen) {
		m_text->setText(c->text);
		m_subtext->setText(c->subtext);
		m_style->clear();
		const QVector<Named> styles = c->kind == "intro" ? introTemplates() : c->kind == "titre" ? titleStyles()
								: QVector<Named>{{"uni", "Uni"}, {"degrade", "Dégradé"}};
		for (const Named &n : styles)
			m_style->addItem(T(n.name), n.id);
		m_style->setCurrentIndex(std::max(0, m_style->findData(c->style)));
		const QString cols[3] = {c->color, c->color2, c->textColor};
		for (int i = 0; i < 3; ++i)
			m_colBtn[i]->setStyleSheet(QString("QPushButton { border: 2px solid %1; }").arg(cols[i]));
	}
	const Transform xf = c->keys.isEmpty() ? c->xf : c->transformAt(std::clamp<qint64>(m_ms - c->start, 0, c->length()));
	m_xfSpin[0]->setValue(xf.x);
	m_xfSpin[1]->setValue(xf.y);
	m_xfSpin[2]->setValue(xf.scale * 100);
	m_xfSpin[3]->setValue(xf.rotation);
	m_xfSpin[4]->setValue(xf.opacity * 100);
	m_animated->setChecked(c->animated);
	m_animated->setEnabled(c->keys.isEmpty());
	m_keyOn->setChecked(c->key.on);
	m_keyS[0]->setValue(int(std::lround(c->key.tolerance * 100)));
	m_keyS[1]->setValue(int(std::lround(c->key.softness * 100)));
	m_keyS[2]->setValue(int(std::lround(c->key.spill * 100)));
	m_keyInfoLbl->setText(c->key.on ? T("Couleur du fond : <b style='color:%1'>■</b> %1. Monte la tolérance si des bouts de fond restent, baisse-la si la personne s'efface.").arg(c->key.color)
					: T("Mets la personne filmée sur fond vert en V2 et le décor (photo, vidéo) en V1 : le décor apparaît derrière."));
	m_stabOn->setChecked(c->stab.on);
	m_stabS[0]->setValue(int(std::lround(c->stab.smooth * 100)));
	m_stabS[1]->setValue(int(std::lround((c->stab.zoom - 1) * 100)));
	m_stabInfo->setText(c->stab.motion.isEmpty() ? T("Pas encore analysé.") : T("Analysé : %1 images mesurées.").arg(c->stab.motion.size()));
	m_speed->setValue(c->speed * 100);
	m_reverse->setChecked(c->reverse);
	m_smooth->setChecked(c->smoothSlow);
	m_animIn->setCurrentIndex(std::max(0, m_animIn->findData(c->animIn)));
	m_animOut->setCurrentIndex(std::max(0, m_animOut->findData(c->animOut)));
	m_animInMs->setValue(c->animInMs / 1000.0);
	m_animOutMs->setValue(c->animOutMs / 1000.0);
	m_trans->setCurrentIndex(std::max(0, m_trans->findData(c->transition)));
	m_transMs->setValue(c->transitionMs > 0 ? c->transitionMs / 1000.0 : 0.8);
	const int row = m_fxList->currentRow();
	m_fxList->clear();
	for (const Effect &e : c->effects)
		m_fxList->addItem(T(nameIn(effectIds(), e.id)));
	if (row >= 0 && row < m_fxList->count())
		m_fxList->setCurrentRow(row);
	m_syncing = false;
	refreshKeys();
}

Clip *StudioMontage::soundClip()
{
	Clip *c = sel();
	if (!c || isAudioTrack(c->track))
		return c;
	for (Clip &o : m_p.clips)
		if (!c->link.isEmpty() && o.link == c->link && isAudioTrack(o.track))
			return &o;
	return nullptr;
}

void StudioMontage::addKey(bool sound)
{
	Clip *c = sound ? soundClip() : sel();
	if (!c)
		return;
	snapshot();
	c = sound ? soundClip() : sel();
	Keyframe k;
	k.t = std::clamp<qint64>(m_ms - c->start, 0, c->length());
	const int near = c->keyAt(k.t, qint64(1000 / std::max(1.0, double(m_p.fps))));
	if (near >= 0)
		k = c->keys[near];
	k.xf = c->transformAt(k.t);
	if (sound) {
		k.volume = m_volume->value() / 100.0;
	} else if (c->keys.isEmpty() && c->animated) {
		// Turning a start → end move into keys keeps it as it was.
		Keyframe a;
		a.t = 0;
		a.xf = c->xf;
		Keyframe b;
		b.t = c->length();
		b.xf = c->xfEnd;
		c->setKey(a);
		c->setKey(b);
		c->animated = false;
	}
	c->setKey(k);
	changed(false);
	refreshInspector();
	if (m_page == 3)
		refreshSound();
}

void StudioMontage::jumpKey(int dir, bool sound)
{
	const Clip *c = sound ? soundClip() : sel();
	if (!c || c->keys.isEmpty())
		return;
	const qint64 local = m_ms - c->start;
	qint64 target = -1;
	if (dir > 0) {
		for (const Keyframe &k : c->keys)
			if ((!sound || k.volume >= 0) && k.t > local + 1) {
				target = k.t;
				break;
			}
	} else {
		for (int i = c->keys.size() - 1; i >= 0; --i)
			if ((!sound || c->keys[i].volume >= 0) && c->keys[i].t < local - 1) {
				target = c->keys[i].t;
				break;
			}
	}
	if (target < 0)
		return;
	setPlayhead(c->start + std::min(target, c->length() - 1));
	refreshInspector();
	if (m_page == 3)
		refreshSound();
}

void StudioMontage::removeKey(bool sound)
{
	Clip *c = sound ? soundClip() : sel();
	if (!c)
		return;
	const int i = c->keyAt(m_ms - c->start, qint64(1000 / std::max(1.0, double(m_p.fps))));
	if (i < 0)
		return;
	snapshot();
	c = sound ? soundClip() : sel();
	if (sound) {
		c->keys[i].volume = -1;
		if (c->keys.size() == 1 || !isAudioTrack(c->track))
			c->keys.remove(i);
		else {
			bool anyVol = false;
			for (const Keyframe &k : c->keys)
				anyVol |= k.volume >= 0;
			if (!anyVol)
				c->keys.clear();
		}
	} else {
		c->keys.remove(i);
	}
	changed(false);
	refreshInspector();
	if (m_page == 3)
		refreshSound();
}

void StudioMontage::refreshKeys()
{
	if (!m_keyInfo)
		return;
	const Clip *c = sel();
	if (!c) {
		m_keyInfo->clear();
		return;
	}
	const qint64 local = m_ms - c->start;
	const int at = c->keyAt(local, qint64(1000 / std::max(1.0, double(m_p.fps))));
	m_syncing = true;
	m_keyEase->setEnabled(at >= 0);
	if (at >= 0)
		m_keyEase->setCurrentIndex(std::max(0, m_keyEase->findData(c->keys[at].ease)));
	m_syncing = false;
	if (c->keys.isEmpty())
		m_keyInfo->setText(T("Pas encore d'image clé. Place la tête de lecture, règle l'image, puis « ◆ Clé ici ». Chaque nouvelle clé crée un mouvement depuis la précédente."));
	else if (local < 0 || local > c->length())
		m_keyInfo->setText(T("%1 images clés. Place la tête de lecture sur le clip pour les modifier.").arg(c->keys.size()));
	else if (at >= 0)
		m_keyInfo->setText(T("◆ Sur la clé %1 / %2 : les réglages ci-dessus la modifient.").arg(at + 1).arg(c->keys.size()));
	else
		m_keyInfo->setText(T("%1 images clés. Entre deux clés : changer un réglage ajoute une clé ici.").arg(c->keys.size()));
}

void StudioMontage::refreshColor()
{
	Clip *c = sel();
	if (!m_prim[0])
		return;
	m_syncing = true;
	const Grade g = c ? c->grade : Grade();
	m_prim[0]->setValue(int(std::lround(g.exposure / 2 * 100)));
	m_prim[1]->setValue(int(std::lround(g.contrast * 100)));
	m_prim[2]->setValue(int(std::lround(g.saturation * 100)));
	m_prim[3]->setValue(int(std::lround(g.temperature * 100)));
	m_prim[4]->setValue(int(std::lround(g.tint * 100)));
	m_wheels[0]->setRgb(g.lift);
	m_wheels[1]->setRgb(g.gamma);
	m_wheels[2]->setRgb(g.gain);
	m_lookAmount->setValue(int(std::lround(g.lookAmount * 100)));
	m_finish->setValue(int(std::lround(g.finish * 100)));
	const Window w = c ? c->window : Window();
	const QStringList ids = {"", "ellipse", "rectangle", "degrade"};
	if (auto *b = m_shapes->button(std::max(0, int(ids.indexOf(w.shape)))))
		b->setChecked(true);
	m_win[0]->setValue(int(w.feather * 100));
	m_win[1]->setValue(int(w.angle));
	m_win[2]->setValue(int(w.exposure * 100));
	m_win[3]->setValue(int(w.saturation * 100));
	m_win[4]->setValue(int(w.warmth * 100));
	m_win[5]->setValue(int(w.blur * 100));
	m_winInvert->setChecked(w.invert);
	m_curves->setCurves(g.curves);
	const Qualifier q = c ? c->qualifier : Qualifier();
	m_qualOn->setChecked(q.on);
	const double qv[11] = {q.hue, q.hueWidth, q.satMin * 100, q.satMax * 100, q.lumMin * 100, q.lumMax * 100, q.softness * 100,
			       q.exposure * 100, q.saturation * 100, q.hueShift * 100, q.warmth * 100};
	for (int i = 0; i < 11; ++i)
		m_qual[i]->setValue(int(std::lround(qv[i])));
	m_qualInvert->setChecked(q.invert);
	if (m_trackInfo)
		m_trackInfo->setText(w.track.isEmpty() ? T("Pas de suivi : la forme reste en place.")
						       : T("Suivi : %1 positions, de %2 à %3 s du clip.")
							     .arg(w.track.size())
							     .arg(w.track.first().t / 1000.0, 0, 'f', 1)
							     .arg(w.track.last().t / 1000.0, 0, 'f', 1));
	m_nodeInfo->setText(g.look.isEmpty() ? T("Aucun look sur ce clip.")
					     : QString("<b>%1</b><br>%2").arg(T(cinelut::nameOf(g.look)), cinelut::nodesOf(g.look).join("<br>")));
	if (!c || (c->kind != "media" && c->kind != "sequence"))
		m_nodeInfo->setText(T("Sélectionne un clip vidéo ou photo sur la timeline pour l'étalonner."));
	m_syncing = false;
}

void StudioMontage::refreshSound()
{
	Clip *c = sel();
	const Clip *a = nullptr;
	if (c) {
		if (isAudioTrack(c->track))
			a = c;
		else
			for (const Clip &o : m_p.clips)
				if (!c->link.isEmpty() && o.link == c->link && isAudioTrack(o.track))
					a = &o;
	}
	m_syncing = true;
	m_volume->setEnabled(a);
	m_fadeIn->setEnabled(a);
	m_fadeOut->setEnabled(a);
	m_mute->setEnabled(a);
	if (m_clipFx) {
		m_clipFx->setEnabled(a);
		static_cast<FxEditor *>(m_clipFx)->set(a ? a->fx : AudioFx());
	}
	if (a) {
		const qint64 local = std::clamp<qint64>(m_ms - a->start, 0, a->length());
		m_volume->setValue(int(std::lround(a->volumeAt(local) * 100)));
		int nVol = 0;
		for (const Keyframe &k : a->keys)
			nVol += k.volume >= 0;
		if (m_volKeyInfo)
			m_volKeyInfo->setText(nVol == 0 ? T("Clés de volume : baisse la musique sous une voix, monte-la à la fin. Place la tête de lecture, règle le volume, puis « ◆ ».")
							 : T("%1 clés de volume. Le curseur règle le volume à la tête de lecture.").arg(nVol));
		m_fadeIn->setValue(a->fadeIn / 1000.0);
		m_fadeOut->setValue(a->fadeOut / 1000.0);
		m_mute->setChecked(a->muted);
		const Media *m = m_p.mediaById(a->mediaId);
		m_soundInfo->setText(m ? m->name() : QString());
	} else {
		m_soundInfo->setText(T("Sélectionne un clip son (pistes A) ou une vidéo."));
	}
	m_syncing = false;
}

void StudioMontage::bladeAtPlayhead()
{
	snapshot();
	bool any = false;
	// The selected clip, or every clip under the playhead when none is selected.
	QStringList ids;
	if (Clip *c = sel())
		ids << c->id;
	else
		for (const Clip &c : m_p.clips)
			if (m_ms > c.start && m_ms < c.end() && c.link.isEmpty())
				ids << c.id;
	for (const Clip &c : m_p.clips)
		if (sel() == nullptr && m_ms > c.start && m_ms < c.end() && !c.link.isEmpty() && c.link == c.id)
			ids << c.id;
	for (const QString &id : ids)
		any |= m_p.split(id, m_ms);
	if (any)
		changed();
}

void StudioMontage::deleteSelected(bool ripple)
{
	if (!sel())
		return;
	snapshot();
	m_p.remove(m_sel, ripple);
	m_sel.clear();
	changed();
}

void StudioMontage::addGenerated(const QString &kind, const QString &style)
{
	snapshot();
	Clip c;
	c.id = m_p.newId("c");
	c.kind = kind;
	c.style = style;
	c.track = kind == "titre" ? 2 : 0;
	c.start = m_ms;
	c.in = 0;
	c.out = kind == "intro" ? 5000 : 4000;
	if (kind == "titre") {
		c.text = T("Votre titre");
		c.subtext = T("Sous-titre");
		c.animOut = "fondu";
	} else if (kind == "intro") {
		c.text = T("StudioSpace présente");
		c.subtext = T("Le titre de votre film");
	}
	// An intro or a plate on V1 pushes what follows (ripple insert).
	if (c.track == 0)
		for (Clip &o : m_p.clips)
			if (o.start >= m_ms)
				o.start += c.out;
	m_p.clips.push_back(c);
	select(c.id);
	changed();
}

void StudioMontage::applyTransition(const QString &id)
{
	Clip *c = sel();
	if (!c) {
		m_status->setText(T("Sélectionne d'abord le clip qui suit la coupe."));
		return;
	}
	snapshot();
	c = sel();
	c->transition = id;
	if (c->transitionMs <= 0)
		c->transitionMs = 800;
	changed();
}

void StudioMontage::addEffect(const QString &id)
{
	Clip *c = sel();
	if (!c) {
		m_status->setText(T("Sélectionne d'abord un clip."));
		return;
	}
	snapshot();
	sel()->effects.push_back({id, 0.5});
	changed();
	m_fxList->setCurrentRow(m_fxList->count() - 1);
}

void StudioMontage::newProject()
{
	m_p = Project();
	m_p.name = T("Nouveau montage");
	// Follow the live settings: programme size and frame rate.
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.base_width > 0) {
		m_p.width = int(ovi.base_width);
		m_p.height = int(ovi.base_height);
		m_p.fps = ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 30;
		m_p.format = m_p.width >= m_p.height ? "16:9" : "9:16";
		m_p.setFormat(m_p.format, std::min(m_p.width, m_p.height));
	}
	m_file.clear();
	m_sel.clear();
	m_undo.clear();
	m_redo.clear();
	m_thumbs.clear();
	m_ms = 0;
	refreshBin();
}

void StudioMontage::openProject()
{
	const QString f = QFileDialog::getOpenFileName(this, T("Ouvrir un montage"), projectsFolder(), T("Montage StudioSpace") + " (*.studiomontage)");
	if (f.isEmpty())
		return;
	loadProjectFile(f);
}

void StudioMontage::loadProjectFile(const QString &f)
{
	bool ok = false;
	Project p = Project::load(f, &ok);
	if (!ok) {
		QMessageBox::warning(this, T("Studio de montage"), T("Ce fichier n'est pas un montage StudioSpace."));
		return;
	}
	saveProject();
	m_p = p;
	m_file = f;
	m_sel.clear();
	m_undo.clear();
	m_redo.clear();
	m_thumbs.clear();
	appsettings::set("montage/dernier", f);
	refreshBin();
	setPlayhead(0);
	changed();
	refreshMulticam(true);
}

bool StudioMontage::saveProject(bool ask)
{
	if (m_file.isEmpty() || ask) {
		const QString name = (m_p.name.isEmpty() ? T("Montage") : m_p.name) + ".studiomontage";
		const QString f = QFileDialog::getSaveFileName(this, T("Enregistrer le montage"), projectsFolder() + "/" + name,
							       T("Montage StudioSpace") + " (*.studiomontage)");
		if (f.isEmpty())
			return false;
		m_file = f.endsWith(".studiomontage") ? f : f + ".studiomontage";
		m_p.name = QFileInfo(m_file).completeBaseName();
	}
	const bool ok = m_p.save(m_file);
	if (ok) {
		appsettings::set("montage/dernier", m_file);
		m_dirty = false;
		m_status->setText(T("Montage enregistré."));
	}
	changed(false);
	m_dirty = false;
	return ok;
}

void StudioMontage::autoSave()
{
	if (!m_dirty || m_p.clips.isEmpty())
		return;
	if (m_file.isEmpty()) {
		m_file = projectsFolder() + "/" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm") + ".studiomontage";
		m_p.name = QFileInfo(m_file).completeBaseName();
	}
	if (m_p.save(m_file)) {
		appsettings::set("montage/dernier", m_file);
		m_dirty = false;
	}
}

QString StudioMontage::exportPath(const Project &p, const QString &codec) const
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/StudioSpace";
	QDir().mkpath(dir);
	QString name = m_outName->text().trimmed();
	if (name.isEmpty())
		name = T("Mon film");
	if (p.timelineId != "t1")
		name += "_" + p.timelineName;
	name.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
	QString path = QString("%1/%2_%3_%4p%5.%6")
			       .arg(dir, name, QString(p.format).replace(':', 'x'))
			       .arg(std::min(p.width, p.height))
			       .arg(codec == "h264" ? QString() : "_" + codec, codecExtension(codec));
	return path;
}

void StudioMontage::refreshChapters()
{
	if (!m_chapters)
		return;
	const QString yt = youtubeChapters(m_p);
	int n = 0;
	for (const Repere &r : m_p.reperes)
		n += r.kind == "chapitre";
	m_chapters->setPlainText(!yt.isEmpty() ? yt
				 : n == 0 ? T("Pas encore de repère « chapitre ». Pose-en avec Repères ▾ sur la timeline.")
					  : T("YouTube demande au moins 3 chapitres espacés de 10 s ou plus (il y en a %1).").arg(n));
}

void StudioMontage::queueExport()
{
	if (m_p.clips.isEmpty())
		return;
	ExportJob j;
	j.project = m_p;
	j.codec = m_codec->currentData().toString();
	j.gpu = m_gpu->isChecked();
	j.path = exportPath(m_p, j.codec);
	j.label = QString("%1 · %2 · %3p · %4").arg(m_p.timelineName, m_p.format).arg(std::min(m_p.width, m_p.height)).arg(m_codec->currentText().section(QStringLiteral(" · "), 0, 0));
	m_queue.push_back(j);
	m_queueList->addItem(QStringLiteral("○  ") + j.label);
}

void StudioMontage::startExport()
{
	if (m_exporting || m_p.clips.isEmpty())
		return;
	runJobs(false);
}

void StudioMontage::runJobs(bool wholeQueue)
{
	if (m_exporting)
		return;
	QVector<ExportJob> jobs;
	if (wholeQueue) {
		jobs = m_queue;
	} else {
		ExportJob j;
		j.project = m_p;
		j.codec = m_codec->currentData().toString();
		j.gpu = m_gpu->isChecked();
		j.path = exportPath(m_p, j.codec);
		jobs.push_back(j);
	}
	if (jobs.isEmpty())
		return;
	stopPlay();
	m_exporting = true;
	m_cancel = false;
	m_exportBtn->setEnabled(false);
	m_cancelBtn->setEnabled(true);
	m_progress->setValue(0);
	m_exportInfo->setText(T("Export en cours…"));
	std::thread([this, jobs, wholeQueue] {
		QStringList done;
		QString lastError;
		for (int k = 0; k < jobs.size() && !m_cancel; ++k) {
			const ExportJob &job = jobs[k];
			if (wholeQueue)
				QMetaObject::invokeMethod(this, [this, k] {
					if (QListWidgetItem *it = m_queueList->item(k))
						it->setText(QStringLiteral("◐  ") + it->text().mid(3));
				});
			ExportSettings s;
			s.path = job.path;
			s.codec = job.codec;
			s.gpu = job.gpu;
			QElapsedTimer timer;
			timer.start();
			const qint64 d = job.project.duration();
			const int total = int(jobs.size());
			const ExportResult r = exportProject(job.project, s, [this, &timer, d, k, total](double f) {
				const double el = timer.elapsed() / 1000.0;
				QMetaObject::invokeMethod(this, [this, f, el, d, k, total] {
					m_progress->setValue(int((k + f) / total * 1000));
					const double speed = el > 0 ? f * d / 1000.0 / el : 0;
					const double left = f > 0.01 ? el * (1 - f) / f : 0;
					QString t = T("Export : %1 % · %2× le temps réel · encore %3 s").arg(int(f * 100)).arg(speed, 0, 'f', 1).arg(int(left));
					if (total > 1)
						t = T("Version %1 sur %2 · ").arg(k + 1).arg(total) + t;
					m_exportInfo->setText(t);
				});
				return !m_cancel.load();
			});
			// YouTube chapters next to the film.
			const QString yt = youtubeChapters(job.project);
			if (r.ok && !yt.isEmpty()) {
				QFile f(QFileInfo(job.path).absolutePath() + "/" + QFileInfo(job.path).completeBaseName() + "_chapitres_youtube.txt");
				if (f.open(QIODevice::WriteOnly | QIODevice::Text))
					f.write(yt.toUtf8());
			}
			if (r.ok)
				done << T("%1 (%2 s, %3, %4)").arg(QFileInfo(job.path).fileName().toHtmlEscaped()).arg(r.seconds, 0, 'f', 0).arg(r.encoder)
						.arg(r.loudness < 0 && r.loudness > -60 ? QString("%1 LUFS").arg(r.loudness, 0, 'f', 1) : T("son tel quel"));
			else
				lastError = r.error;
			if (wholeQueue)
				QMetaObject::invokeMethod(this, [this, k, ok = r.ok] {
					if (QListWidgetItem *it = m_queueList->item(k))
						it->setText((ok ? QStringLiteral("✓  ") : QStringLiteral("✕  ")) + it->text().mid(3));
				});
			if (!r.ok)
				break;
		}
		QMetaObject::invokeMethod(this, [this, done, lastError, wholeQueue] {
			m_exporting = false;
			m_exportBtn->setEnabled(true);
			m_cancelBtn->setEnabled(false);
			if (lastError.isEmpty() && !m_cancel) {
				m_progress->setValue(1000);
				m_exportInfo->setText(T("Terminé :") + "<br>" + done.join("<br>"));
				if (wholeQueue)
					m_queue.clear();
			} else {
				m_progress->setValue(0);
				m_exportInfo->setText(lastError == "cancelled" || m_cancel ? T("Export annulé.") : T("L'export a échoué : %1").arg(lastError));
			}
		});
	}).detach();
}

void StudioMontage::keyPressEvent(QKeyEvent *e)
{
	const bool ctrl = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
	const bool shift = e->modifiers() & Qt::ShiftModifier;
	if (qobject_cast<QLineEdit *>(focusWidget()) || qobject_cast<QDoubleSpinBox *>(focusWidget())) {
		QDialog::keyPressEvent(e);
		return;
	}
	const qint64 frame = qint64(std::lround(1000 / m_p.fps));
	// Multicam: 1-9 = cameras, 0 = programme (Shift: always cut here).
	// Works on QWERTY and AZERTY rows (where the digits need Shift).
	if (m_p.multicam() && !ctrl) {
		static const QString azerty = QString::fromUtf8("&é\"'(-è_ç"); // keys 1..9 without Shift
		static const QString qwertyShift = QStringLiteral(")!@#$%^&*(");          // keys 0..9
		int key = -1;
		bool cut = false;
		if (e->key() >= Qt::Key_0 && e->key() <= Qt::Key_9) {
			key = e->key() - Qt::Key_0;
			cut = shift && !(e->modifiers() & Qt::KeypadModifier);
		} else if (!shift && e->text().size() == 1 && (azerty.contains(e->text()) || e->text() == QString::fromUtf8("à"))) {
			key = e->text() == QString::fromUtf8("à") ? 0 : int(azerty.indexOf(e->text())) + 1;
			if (key == 6 && m_p.angles.size() < 6)
				key = -1; // "-" stays the timeline zoom
		} else if (shift && !e->text().isEmpty() && qwertyShift.contains(e->text())) {
			key = int(qwertyShift.indexOf(e->text()));
			cut = true;
		}
		if (key >= 0) {
			takeAngle(key, cut);
			return;
		}
	}
	switch (e->key()) {
	case Qt::Key_T:
		m_trimBtn->setChecked(true);
		m_timeline->setTrim(true);
		return;
	case Qt::Key_N:
		if (e->modifiers() & Qt::AltModifier)
			nestSelection();
		else
			m_magnetBtn->toggle();
		return;
	case Qt::Key_I:
		m_markIn = (m_markIn == m_ms && !shift) ? -1 : m_ms;
		if (shift)
			m_markIn = -1;
		m_timeline->update();
		return;
	case Qt::Key_O:
		m_markOut = shift ? -1 : m_ms;
		m_timeline->update();
		return;
	case Qt::Key_F9:
		threePoint(true);
		return;
	case Qt::Key_F10:
		threePoint(false);
		return;
	case Qt::Key_Space:
		togglePlay();
		return;
	case Qt::Key_K:
		stopPlay();
		return;
	case Qt::Key_L:
		if (!m_playing)
			togglePlay();
		return;
	case Qt::Key_J:
		stopPlay();
		setPlayhead(m_ms - 1000);
		return;
	case Qt::Key_Left:
		setPlayhead(m_ms - (shift ? 1000 : frame));
		return;
	case Qt::Key_Right:
		setPlayhead(m_ms + (shift ? 1000 : frame));
		return;
	case Qt::Key_Home:
		setPlayhead(0);
		return;
	case Qt::Key_End:
		setPlayhead(m_p.duration());
		return;
	case Qt::Key_B:
		if (ctrl)
			bladeAtPlayhead();
		else {
			m_bladeBtn->setChecked(true);
			m_timeline->setBlade(true);
		}
		return;
	case Qt::Key_A:
		m_timeline->setBlade(false);
		if (auto *b = qobject_cast<QPushButton *>(m_bladeBtn->group() ? m_bladeBtn->group()->buttons().first() : nullptr))
			b->setChecked(true);
		return;
	case Qt::Key_Delete:
	case Qt::Key_Backspace:
		deleteSelected(shift);
		return;
	case Qt::Key_Z:
		if (ctrl) {
			shift ? redo() : undo();
			return;
		}
		break;
	case Qt::Key_S:
		if (ctrl) {
			saveProject();
			return;
		}
		break;
	case Qt::Key_Plus:
	case Qt::Key_Equal:
		m_timeline->zoomBy(1.4);
		return;
	case Qt::Key_Minus:
		m_timeline->zoomBy(1 / 1.4);
		return;
	case Qt::Key_Escape:
		if (m_playing) {
			stopPlay();
			return;
		}
		break;
	default:
		break;
	}
	QDialog::keyPressEvent(e);
}

void StudioMontage::closeEvent(QCloseEvent *e)
{
	if (m_exporting) {
		if (QMessageBox::question(this, T("Studio de montage"), T("Un export est en cours. L'annuler et fermer ?")) != QMessageBox::Yes) {
			e->ignore();
			return;
		}
		m_cancel = true;
	}
	stopPlay();
	autoSave();
	if (!m_file.isEmpty())
		m_p.save(m_file);
	QDialog::closeEvent(e);
}

QWidget *StudioMontage::buildMulticam()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	m_mcInfo = new QLabel;
	m_mcInfo->setWordWrap(true);
	l->addWidget(m_mcInfo);
	auto *grid = new QWidget;
	m_mcGrid = new QGridLayout(grid);
	m_mcGrid->setContentsMargins(0, 0, 0, 0);
	m_mcGrid->setSpacing(8);
	l->addWidget(grid);
	l->addStretch();
	l->addWidget(hint(T("Pendant la lecture, appuie sur 1 à 9 : la coupe se fait là, comme en régie. "
			    "À l'arrêt, le chiffre change l'angle du plan sous la tête de lecture. "
			    "0 = programme. Maj + chiffre : couper ici même à l'arrêt.")));
	m_mcTimer = new QTimer(this);
	m_mcTimer->setInterval(350);
	connect(m_mcTimer, &QTimer::timeout, this, [this] {
		if (m_mcPage && m_mcPage->isVisible() && m_ms != m_mcShownMs)
			refreshMulticam();
	});
	m_mcTimer->start();
	return w;
}

void StudioMontage::refreshMulticam(bool rebuild)
{
	if (!m_mcGrid)
		return;
	QStringList ids;
	if (m_p.multicam()) {
		ids = m_p.angles;
		ids.push_back(m_p.programMedia);
	}
	if (rebuild || ids != m_mcIds) {
		for (QToolButton *b : m_mcBtns)
			b->deleteLater();
		m_mcBtns.clear();
		m_mcReaders.clear();
		m_mcIds = ids;
		for (int i = 0; i < ids.size(); ++i) {
			auto *b = new QToolButton;
			b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
			b->setIconSize(QSize(176, 99));
			b->setCheckable(true);
			b->setCursor(Qt::PointingHandCursor);
			b->setStyleSheet("QToolButton { background: #0D1846; border: 2px solid #0D1846; border-radius: 10px; color: #fff; "
					 "font-weight: 600; padding: 4px; }"
					 "QToolButton:hover { border-color: #1A5BFF; }"
					 "QToolButton:checked { border-color: #FFD60A; }");
			const bool programme = ids[i] == m_p.programMedia;
			const int key = programme ? 0 : i + 1;
			b->setText(programme ? T("0 · Programme") : m_p.angleName(ids[i]));
			connect(b, &QToolButton::clicked, this, [this, key] { takeAngle(key, false); });
			m_mcGrid->addWidget(b, i / 2, i % 2);
			m_mcBtns.push_back(b);
		}
		if (m_editTabs && m_mcPage)
			m_editTabs->setTabVisible(m_editTabs->indexOf(m_mcPage), !ids.isEmpty());
		if (m_editTabs && m_mcPage && !ids.isEmpty())
			m_editTabs->setCurrentWidget(m_mcPage);
	}
	if (ids.isEmpty()) {
		m_mcInfo->setText(T("Ce montage n'est pas un direct enregistré caméra par caméra."));
		return;
	}
	// The moment of the live under the playhead.
	const QString under = m_p.multicamClipAt(m_ms);
	const Clip *c = m_p.clipById(under);
	const Media *cm = c ? m_p.mediaById(c->mediaId) : nullptr;
	const double live = c && cm ? c->sourceAt(double(m_ms)) + cm->syncMs : double(m_ms);
	for (int i = 0; i < ids.size(); ++i) {
		const Media *m = m_p.mediaById(ids[i]);
		if (!m)
			continue;
		auto &r = m_mcReaders[ids[i]];
		if (!r) {
			r = std::make_unique<VideoReader>();
			r->open(m->path);
		}
		const double t = live - m->syncMs;
		QImage img;
		if (r->isOpen() && t >= 0 && (m->durationMs <= 0 || t < m->durationMs))
			img = r->frameAt(t, 352, 198);
		if (img.isNull()) {
			img = QImage(352, 198, QImage::Format_RGB32);
			img.fill(QColor("#070B24"));
			QPainter pa(&img);
			pa.setPen(QColor("#7E8BC4"));
			QFont f = pa.font();
			f.setPixelSize(20);
			pa.setFont(f);
			pa.drawText(img.rect(), Qt::AlignCenter, T("Pas d'image ici"));
		}
		m_mcBtns[i]->setIcon(QIcon(QPixmap::fromImage(img)));
		m_mcBtns[i]->setChecked(c && c->mediaId == ids[i]);
	}
	m_mcInfo->setText(T("Direct enregistré avec %1 caméras. À l'antenne ici : %2.")
				  .arg(m_p.angles.size())
				  .arg(c ? (c->mediaId == m_p.programMedia ? T("le programme") : m_p.angleName(c->mediaId))
					 : T("aucun plan")));
	m_mcShownMs = m_ms;
}

void StudioMontage::takeAngle(int key, bool cut)
{
	if (!m_p.multicam())
		return;
	const QString media = key == 0 ? m_p.programMedia : key <= m_p.angles.size() ? m_p.angles[key - 1] : QString();
	if (media.isEmpty())
		return;
	snapshot();
	QString id;
	if (m_playing || cut)
		id = m_p.cutToAngle(m_ms, media);
	else if (const QString under = m_p.multicamClipAt(m_ms); !under.isEmpty() && m_p.switchAngle(under, media))
		id = under;
	else if (const Clip *c = m_p.clipById(m_p.multicamClipAt(m_ms)); c && c->mediaId == media)
		id = c->id;
	if (id.isEmpty()) {
		m_undo.pop_back();
		m_status->setText(T("Cette caméra n'a pas d'image à ce moment-là."));
		return;
	}
	changed();
	refreshMulticam();
}

void StudioMontage::threePoint(bool insert)
{
	// The media: the one chosen in the bin (small or large).
	QString media;
	for (QListWidget *b : {m_binSmall, m_bin})
		if (b && b->currentItem() && media.isEmpty())
			media = b->currentItem()->data(Qt::UserRole).toString();
	const Media *m = m_p.mediaById(media);
	if (!m) {
		m_status->setText(T("Choisis d'abord un média dans « Médias »."));
		return;
	}
	const qint64 at = m_markIn >= 0 ? m_markIn : m_ms;
	const qint64 full = m->kind == Media::Image ? 5000 : m->durationMs;
	const qint64 len = m_markOut > at ? std::min(full, m_markOut - at) : full;
	// The track: the selected clip's video track, else V1.
	int track = 0;
	if (const Clip *c = sel(); c && isVideoTrack(c->track))
		track = c->track;
	snapshot();
	const QString id = m_p.placeEdit(media, 0, len, track, at, insert);
	if (id.isEmpty()) {
		m_undo.pop_back();
		return;
	}
	select(id);
	m_markIn = m_markOut = -1;
	setPlayhead(at + len);
	changed();
}

QWidget *StudioMontage::buildMoments()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->addWidget(hint(T("Chaque ★ posé pendant le direct devient une séquence : 20 s avant, 10 s après, "
			    "avec tout le montage (angles, titres, sous-titres). Double-clique pour l'ouvrir.")));
	m_momentsList = new QListWidget;
	m_momentsList->setIconSize(QSize(128, 72));
	m_momentsList->setSpacing(3);
	l->addWidget(m_momentsList, 1);
	m_momentsVertical = new QCheckBox(T("En vertical 9:16 (Reels, TikTok, Shorts)"));
	l->addWidget(m_momentsVertical);
	auto *row = new QHBoxLayout;
	auto *open = new QPushButton(T("Ouvrir la séquence"));
	auto *all = new QPushButton(T("Tout créer"));
	open->setObjectName("pill");
	all->setObjectName("pill");
	row->addWidget(open);
	row->addWidget(all);
	l->addLayout(row);
	auto openSel = [this] {
		const auto *it = m_momentsList->currentItem();
		if (!it)
			return;
		const QString f = makeSequence(it->data(Qt::UserRole).toInt(), m_momentsVertical->isChecked());
		if (!f.isEmpty())
			loadProjectFile(f);
	};
	connect(m_momentsList, &QListWidget::itemDoubleClicked, this, openSel);
	connect(open, &QPushButton::clicked, this, openSel);
	connect(all, &QPushButton::clicked, this, [this] {
		int n = 0;
		for (int i = 0; i < m_momentsList->count(); ++i)
			n += !makeSequence(m_momentsList->item(i)->data(Qt::UserRole).toInt(), m_momentsVertical->isChecked()).isEmpty();
		m_status->setText(QString(T("%1 séquences enregistrées à côté du montage.")).arg(n));
	});
	return w;
}

void StudioMontage::refreshMoments()
{
	if (!m_momentsList)
		return;
	int count = 0;
	for (const Repere &r : m_p.reperes)
		count += r.kind == "moment";
	if (count == m_momentsCount && m_momentsList->count() == count)
		return;
	m_momentsCount = count;
	m_momentsList->clear();
	if (m_editTabs && m_momentsPage)
		m_editTabs->setTabVisible(m_editTabs->indexOf(m_momentsPage), count > 0);
	Renderer r;
	int n = 0;
	for (int i = 0; i < m_p.reperes.size(); ++i) {
		const Repere &rp = m_p.reperes[i];
		if (rp.kind != "moment")
			continue;
		++n;
		const QImage img = r.render(m_p, std::min(rp.ms, std::max<qint64>(0, m_p.duration() - 1)), 256, 144);
		auto *it = new QListWidgetItem(QIcon(QPixmap::fromImage(img)),
					       QString("★ %1  ·  %2\n%3").arg(n).arg(tc(rp.ms, m_p.fps).mid(3, 5))
						       .arg(rp.title.isEmpty() ? T("Moment fort") : rp.title));
		it->setData(Qt::UserRole, i);
		m_momentsList->addItem(it);
	}
}

QString StudioMontage::makeSequence(int i, bool vertical)
{
	if (i < 0 || i >= m_p.reperes.size())
		return {};
	const Repere &rp = m_p.reperes[i];
	int n = 0;
	for (int k = 0; k <= i; ++k)
		n += m_p.reperes[k].kind == "moment";
	const qint64 a = std::max<qint64>(0, rp.ms - kMomentBeforeMs);
	const qint64 b = std::min(m_p.duration(), rp.ms + kMomentAfterMs);
	if (b - a < 1000)
		return {};
	const QString base = m_p.name.isEmpty() ? T("Montage") : m_p.name;
	Project q = excerpt(m_p, a, b, QString("%1 ★ %2").arg(base).arg(n) + (rp.title.isEmpty() ? QString() : " " + rp.title));
	if (vertical) {
		q.setFormat("9:16", 1080);
		autoReframe(q); // the person stays in the vertical frame
	}
	const QFileInfo fi(m_file);
	const QString dir = m_file.isEmpty() ? projectsFolder() : fi.absolutePath();
	QString f = QString("%1/%2 ★ %3%4.studiomontage").arg(dir, m_file.isEmpty() ? base : fi.completeBaseName()).arg(n)
			    .arg(vertical ? " 9x16" : "");
	return q.save(f) ? f : QString();
}

int StudioMontage::captureTour(const QString &dir)
{
	QDir().mkpath(dir);
	show();
	auto wait = [](int ms) {
		QEventLoop loop;
		QTimer::singleShot(ms, &loop, &QEventLoop::quit);
		loop.exec();
	};
	auto firstOn = [this](int track, const QString &kind) -> QString {
		for (const Clip &c : m_p.clips)
			if (c.track == track && (kind.isEmpty() || c.kind == kind))
				return c.id;
		return QString();
	};
	wait(800);
	// A green-screen / shaky-camera project: its two inspector shots only.
	auto showInInspector = [](QWidget *w) {
		for (QWidget *p = w; p; p = p->parentWidget())
			if (auto *sa = qobject_cast<QScrollArea *>(p)) {
				sa->ensureWidgetVisible(w, 0, 0);
				sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->value() + 260);
				break;
			}
	};
	// Assistants (lot 3): SS_CAPTURE_IA=1, the shots that fit the project.
	if (qEnvironmentVariableIsSet("SS_CAPTURE_IA")) {
		auto reveal = [](QWidget *w) {
			for (QWidget *p = w; p; p = p->parentWidget())
				if (auto *sa = qobject_cast<QScrollArea *>(p)) {
					sa->ensureWidgetVisible(w, 0, 0);
					const QPoint at = w->mapTo(sa->widget(), QPoint(0, 0));
					sa->verticalScrollBar()->setValue(at.y() - 40);
					break;
				}
		};
		m_pages->button(1)->setChecked(true);
		showPage(1);
		m_editTabs->setCurrentWidget(m_aiPage);
		refreshAi();
		wait(800);
		if (m_p.multicam()) {
			reveal(m_angleBtn);
			grab().save(dir + "/7e_angle_avant.png");
			autoAnglesUi();
			m_editTabs->setCurrentWidget(m_aiPage);
			setPlayhead(12000);
			reveal(m_angleBtn);
			wait(2500);
			grab().save(dir + "/7f_angle_auto.png");
		} else if (m_p.height > m_p.width) {
			for (const SubLine &sl : std::as_const(m_p.subtitles))
				if (sl.a > 6000 && sl.words.size() >= 2) {
					setPlayhead(sl.words[1].a + 90);
					break;
				}
			wait(2500);
			grab().save(dir + "/7h_version_9x16.png");
		} else {
			findSilencesUi();
			if (!m_silences.isEmpty()) {
				m_silList->setCurrentRow(1);
				m_markIn = m_silences.value(1).a;
				m_markOut = m_silences.value(1).b;
				setPlayhead(std::max<qint64>(0, m_markIn - 600));
			}
			reveal(m_silThr);
			wait(2000);
			grab().save(dir + "/7a_silences.png");
			openTextEdit();
			m_textDlg->resize(1100, 640);
			// Choose the sentence "La paix que Dieu donne, pas celle du monde."
			int first = -1, last = -1;
			for (int i = 0; i < m_textWords.size(); ++i) {
				if (first < 0 && m_textWords[i].text == "La")
					first = i;
				if (first >= 0 && last < 0 && m_textWords[i].text == "monde.")
					last = i;
			}
			if (first >= 0 && last >= 0) {
				QTextCursor c(m_textView->document());
				int a = -1, b = -1;
				for (QTextBlock bl = m_textView->document()->begin(); bl.isValid(); bl = bl.next())
					for (auto it = bl.begin(); !it.atEnd(); ++it) {
						const int w = it.fragment().charFormat().property(QTextFormat::UserProperty).toInt() - 1;
						if (w == first)
							a = it.fragment().position();
						if (w == last)
							b = it.fragment().position() + it.fragment().length();
					}
				if (a >= 0 && b > a) {
					c.setPosition(a);
					c.setPosition(b, QTextCursor::KeepAnchor);
					m_textView->setTextCursor(c);
				}
			}
			setPlayhead(m_textWords.value(4).a + 50);
			wait(1500);
			m_textDlg->grab().save(dir + "/7b_texte.png");
			m_textDlg->hide();
			m_aiSubStyle->setCurrentIndex(std::max(0, m_aiSubStyle->findData("pop")));
			makeAnimatedSubtitles();
			reveal(m_aiSubStyle);
			if (m_p.subtitles.size() > 1)
				setPlayhead(m_p.subtitles[1].words.value(1).a + 90);
			wait(2500);
			grab().save(dir + "/7c_sous_titres_animes.png");
			m_search->setText(QStringLiteral("paix"));
			reveal(m_search);
			if (m_searchList->count() > 0)
				m_searchList->setCurrentRow(0);
			wait(1500);
			grab().save(dir + "/7d_recherche.png");
		}
		return 0;
	}
	bool special = false;
	const QVector<Clip> clipsNow = m_p.clips; // selecting refreshes the inspector, which may write back
	for (const Clip &c : clipsNow)
		if (c.key.on || c.stab.on) {
			special = true;
			m_pages->button(1)->setChecked(true);
			showPage(1);
			select(c.id);
			setPlayhead(c.start + 2000);
			wait(600);
			showInInspector(c.key.on ? static_cast<QWidget *>(m_keyOn) : static_cast<QWidget *>(m_stabOn));
			wait(2500);
			grab().save(dir + (c.key.on ? "/2k_incrustation.png" : "/2l_stabilisation.png"));
		}
	for (const Clip &c : clipsNow)
		if (!c.fx.isNeutral()) {
			// Sound: the mixer while the voice speaks over the music.
			special = true;
			m_pages->button(3)->setChecked(true);
			showPage(3);
			select(c.id);
			setPlayhead(3200);
			for (QWidget *w : std::as_const(m_strips))
				if (static_cast<MixStrip *>(w)->track == kA1 + 1)
					static_cast<MixStrip *>(w)->fxBtn->setChecked(true);
			measureFilm();
			std::vector<float> buf(4800 * 2);
			m_metersDemo = true;
			for (qint64 t = 1800; t <= 3200; t += 100) {
				m_audio->mix.mix(m_p, t, 4800, buf.data());
				tickMeters();
			}
			wait(2500);
			grab().save(dir + "/4c_mixeur.png");
			showInInspector(m_loudInfo);
			for (qint64 t = 3300; t <= 3600; t += 100) {
				m_audio->mix.mix(m_p, t, 4800, buf.data());
				tickMeters();
			}
			wait(1500);
			grab().save(dir + "/4d_master_lufs.png");
			m_metersDemo = false;
			break;
		}
	if (special)
		return 0;
	struct Step {
		int page;
		QString clip;
		qint64 ms;
		const char *name;
	};
	QString v1 = firstOn(0, "media");
	qint64 v1mid = 0;
	for (const Clip &c : m_p.clips)
		if (c.id == v1)
			v1mid = c.start + c.length() / 2;
	const QString title = firstOn(2, QString());
	qint64 titleMs = 0;
	for (const Clip &c : m_p.clips)
		if (c.id == title)
			titleMs = c.start + c.length() / 2;
	const QList<Step> steps = {
		{0, QString(), v1mid, "1_medias"},
		{1, title, titleMs, "2_montage"},
		{2, v1, v1mid, "3_couleur"},
		{3, v1, v1mid, "4_son"},
		{4, QString(), v1mid, "5_export"},
	};
	for (const Step &s : steps) {
		m_pages->button(s.page)->setChecked(true);
		showPage(s.page);
		select(s.clip);
		setPlayhead(s.ms);
		wait(2500);
		grab().save(QString("%1/%2.png").arg(dir, s.name));
	}
	// Montage page: the transitions and titles tabs.
	m_pages->button(1)->setChecked(true);
	showPage(1);
	select(v1);
	auto *tabs = qobject_cast<QTabWidget *>(m_left->widget(1));
	if (!tabs)
		tabs = m_left->widget(1)->findChild<QTabWidget *>();
	if (tabs) {
		tabs->setCurrentIndex(1);
		wait(1200);
		grab().save(dir + "/2b_transitions.png");
		tabs->setCurrentIndex(2);
		wait(1200);
		grab().save(dir + "/2c_titres.png");
		tabs->setCurrentIndex(3);
		wait(1200);
		grab().save(dir + "/2d_effets.png");
		if (m_p.multicam() && m_mcPage) {
			tabs->setCurrentWidget(m_mcPage);
			setPlayhead(v1mid);
			wait(1500);
			grab().save(dir + "/2e_multicam.png");
			// A new cut on camera 2, as with the key "2" while playing.
			const qint64 at = std::min<qint64>(m_p.duration() * 45 / 100, m_p.duration() - 1000);
			setPlayhead(at);
			takeAngle(2, true);
			select(m_p.multicamClipAt(at));
			wait(1800);
			grab().save(dir + "/2f_multicam_coupe.png");
		}
		if (m_momentsPage && m_momentsList->count() > 0) {
			tabs->setCurrentWidget(m_momentsPage);
			m_momentsList->setCurrentRow(0);
			wait(1200);
			grab().save(dir + "/2g_moments.png");
		}
	}
	// Key frames: a push-in that settles, then a volume dip under a voice.
	if (!v1.isEmpty()) {
		m_pages->button(1)->setChecked(true);
		showPage(1);
		select(v1);
		if (tabs)
			tabs->setCurrentIndex(0);
		qint64 st = 0, len = 0;
		if (const Clip *c = sel())
			st = c->start, len = c->length();
		setPlayhead(st + len * 15 / 100);
		addKey(false);
		setPlayhead(st + len * 70 / 100);
		m_xfSpin[2]->setValue(135);
		m_xfSpin[0]->setValue(0.12);
		setPlayhead(st + len * 15 / 100);
		m_keyEase->setCurrentIndex(m_keyEase->findData("rebond"));
		setPlayhead(st + len * 45 / 100);
		wait(2500);
		grab().save(dir + "/2h_images_cles.png");
		m_pages->button(3)->setChecked(true);
		showPage(3);
		if (!soundClip()) // multicam: the programme sound runs whole on A1
			select(firstOn(kA1, QString()));
		setPlayhead(st + len * 20 / 100);
		addKey(true);
		setPlayhead(st + len * 40 / 100);
		addKey(true);
		m_volume->setValue(30);
		setPlayhead(st + len * 75 / 100);
		addKey(true);
		m_volume->setValue(30);
		setPlayhead(st + len * 90 / 100);
		addKey(true);
		m_volume->setValue(100);
		setPlayhead(st + len * 55 / 100);
		wait(2000);
		grab().save(dir + "/4b_cles_volume.png");
	}
	// Timelines and nesting: a passage becomes one clip, more tracks, a copy.
	if (m_p.duration() > 16000) {
		m_pages->button(1)->setChecked(true);
		showPage(1);
		const QString main = m_p.timelineId;
		m_p.addTimeline(T("Version 9:16"), true);
		m_markIn = 6000;
		m_markOut = 14000;
		nestSelection();
		m_p.renameTimeline(m_p.timelines.last().id, T("Débat Grace et Nadia"));
		m_p.addTrack(false);
		m_p.addTrack(true);
		changed();
		setPlayhead(9000);
		wait(2500);
		grab().save(dir + "/2i_imbrication.png");
		for (const Clip &c : std::as_const(m_p.clips))
			if (c.kind == "sequence" && isVideoTrack(c.track)) {
				openTimeline(c.sequence);
				break;
			}
		setPlayhead(3000);
		wait(2500);
		grab().save(dir + "/2j_timeline_imbriquee.png");
		openTimeline(main);
	}
	// Colour page: before/after, wheels, then the window with its mask.
	m_pages->button(2)->setChecked(true);
	showPage(2);
	select(v1);
	m_compare->setCurrentIndex(m_compare->findData(4));
	wait(2500);
	grab().save(dir + "/3b_avant_apres.png");
	m_compare->setCurrentIndex(m_compare->findData(1));
	m_nodeGroup->button(2)->click();
	wait(2000);
	grab().save(dir + "/3c_roues.png");
	// Curves, qualifier (skin), tracking, shot match — with the scopes.
	if (Clip *c = sel()) {
		auto *sm = findChild<QComboBox *>("scopeMode");
		snapshot();
		c->grade.curves[0] = {QPointF(0.25, 0.19), QPointF(0.75, 0.82)};
		c->grade.curves[3] = {QPointF(0.5, 0.47)};
		changed(false);
		refreshColor();
		m_compare->setCurrentIndex(m_compare->findData(1));
		m_nodeGroup->button(6)->click();
		if (sm)
			sm->setCurrentIndex(1);
		wait(2500);
		grab().save(dir + "/3f_courbes_parade.png");
		c = sel();
		c->qualifier.on = true;
		c->qualifier.hue = 22;
		c->qualifier.hueWidth = 18;
		c->qualifier.satMin = 0.18;
		c->qualifier.satMax = 0.85;
		c->qualifier.lumMin = 0.12;
		c->qualifier.lumMax = 0.8;
		c->qualifier.warmth = 0.35;
		c->qualifier.exposure = 0.15;
		changed(false);
		refreshColor();
		m_nodeGroup->button(7)->click();
		m_compare->setCurrentIndex(m_compare->findData(5));
		if (sm)
			sm->setCurrentIndex(2);
		wait(2500);
		grab().save(dir + "/3g_qualificateur.png");
		// Tracking: an ellipse on a face, followed to the end of the clip.
		c = sel();
		c->window.shape = "ellipse";
		c->window.cx = 0.5;
		c->window.cy = 0.4;
		c->window.w = 0.3;
		c->window.h = 0.55;
		c->window.feather = 0.5;
		c->window.exposure = 0.25;
		c->window.invert = false;
		const qint64 st = c->start;
		setPlayhead(st + 200);
		changed(false);
		m_nodeGroup->button(4)->click();
		trackSelected(1);
		setPlayhead(st + sel()->length() * 7 / 10);
		m_compare->setCurrentIndex(m_compare->findData(3));
		if (sm)
			sm->setCurrentIndex(0);
		wait(2500);
		grab().save(dir + "/3h_suivi.png");
		// Shot match on another camera.
		for (const Clip &o : std::as_const(m_p.clips))
			if (o.id != sel()->id && o.track == 0 && o.kind == "media") {
				const QString target = o.id;
				const qint64 at = o.start + o.length() / 2;
				select(target);
				setPlayhead(at);
				matchShotTo(c->id);
				break;
			}
		m_compare->setCurrentIndex(m_compare->findData(4));
		m_nodeGroup->button(1)->click();
		wait(2500);
		grab().save(dir + "/3i_egaliser.png");
		select(v1);
		setPlayhead(v1mid);
	}
	QString win;
	for (const Clip &c : m_p.clips)
		if (c.window.active()) {
			win = c.id;
			setPlayhead(c.start + c.length() / 2);
		}
	if (!win.isEmpty()) {
		select(win);
		m_nodeGroup->button(4)->click();
		wait(2500);
		grab().save(dir + "/3d_fenetre.png");
		m_compare->setCurrentIndex(m_compare->findData(3));
		wait(2500);
		grab().save(dir + "/3e_masque.png");
	}
	// Export queue: three versions waiting, YouTube chapters ready.
	{
		const qint64 d = m_p.duration();
		int ch = 0;
		for (const Repere &r : std::as_const(m_p.reperes))
			ch += r.kind == "chapitre";
		if (ch < 3 && d > 30000) {
			m_p.reperes.push_back({0, "chapitre", T("Accueil et louange")});
			m_p.reperes.push_back({d / 3, "chapitre", T("Le message")});
			m_p.reperes.push_back({d * 2 / 3, "chapitre", T("Prière et annonces")});
		}
		m_pages->button(4)->setChecked(true);
		showPage(4);
		const QString fmt0 = m_p.format;
		const int side0 = std::min(m_p.width, m_p.height);
		m_codec->setCurrentIndex(0);
		queueExport();
		m_p.setFormat("9:16", 1080);
		queueExport();
		m_p.setFormat(fmt0, side0);
		m_codec->setCurrentIndex(2);
		queueExport();
		m_codec->setCurrentIndex(1);
		if (m_queueList->count() > 0)
			m_queueList->item(0)->setText(QStringLiteral("✓  ") + m_queueList->item(0)->text().mid(3));
		showPage(4);
		wait(1500);
		grab().save(dir + "/5b_file_attente.png");
	}
	// A ★ moment opened as its own sequence (vertical, for Reels).
	for (int i = 0; i < m_p.reperes.size(); ++i)
		if (m_p.reperes[i].kind == "moment") {
			const QString f = makeSequence(i, true);
			if (f.isEmpty())
				break;
			loadProjectFile(f);
			m_pages->button(1)->setChecked(true);
			showPage(1);
			for (const Repere &r : m_p.reperes)
				if (r.kind == "moment") {
					setPlayhead(r.ms);
					break;
				}
			wait(2500);
			grab().save(dir + "/6_sequence_moment.png");
			break;
		}
	return 0;
}

// --- Assistants (lot 3) ------------------------------------------------------------------

namespace {
QString dur(qint64 ms)
{
	const qint64 s = (ms + 500) / 1000;
	return s >= 60 ? QString("%1 min %2").arg(s / 60).arg(s % 60, 2, 10, QChar('0')) : QString("%1 s").arg(s);
}
} // namespace

QWidget *StudioMontage::buildAiPanel()
{
	auto *inner = new QWidget;
	inner->setObjectName("inner");
	auto *l = new QVBoxLayout(inner);
	l->setSpacing(6);

	// What is said.
	l->addWidget(section(T("Ce qui est dit")));
	m_aiWords = hint(QString());
	l->addWidget(m_aiWords);
	m_sttBtn = pill(T("Transcrire le son (sur cet ordinateur)"));
	l->addWidget(m_sttBtn);
	auto *srtBtn = pill(T("Importer un .srt comme texte"));
	l->addWidget(srtBtn);
	connect(m_sttBtn, &QPushButton::clicked, this, &StudioMontage::transcribeAll);
	connect(srtBtn, &QPushButton::clicked, this, [this] {
		const QString f = QFileDialog::getOpenFileName(this, T("Texte du film"), QString(), "SubRip (*.srt)");
		if (f.isEmpty())
			return;
		// The .srt follows the film: its lines go to the sound of each clip.
		snapshot();
		const QVector<SubLine> lines = readSrt(f);
		for (const Clip &c : std::as_const(m_p.clips))
			if (isAudioTrack(c.track) && c.kind == "media") {
				QVector<SubLine> local;
				for (const SubLine &s : lines)
					if (s.b > c.start && s.a < c.end())
						local.push_back({qint64(c.in + (s.a - c.start) * c.speed), qint64(c.in + (s.b - c.start) * c.speed), s.text, {}});
				QVector<Word> ws = m_p.transcripts.value(c.mediaId);
				ws += wordsFromLines(local);
				std::sort(ws.begin(), ws.end(), [](const Word &a, const Word &b) { return a.a < b.a; });
				m_p.transcripts[c.mediaId] = ws;
			}
		changed();
	});

	// Silences.
	l->addWidget(section(T("Couper les silences")));
	{
		auto *f = new QFormLayout;
		f->setVerticalSpacing(3);
		m_silThr = new QSlider(Qt::Horizontal);
		m_silThr->setRange(-60, -24);
		m_silThr->setValue(-40);
		m_silThr->setToolTip(T("Plus fort que ce niveau, c'est de la parole. Monte-le si la salle est bruyante."));
		f->addRow(T("Seuil"), m_silThr);
		m_silMin = new QComboBox;
		for (int ms : {400, 700, 1000, 1500, 2500})
			m_silMin->addItem(T("plus de %1 s").arg(ms / 1000.0, 0, 'f', 1), ms);
		m_silMin->setCurrentIndex(1);
		f->addRow(T("Pauses"), m_silMin);
		l->addLayout(f);
		m_silFillers = new QCheckBox(T("Aussi les « euh », « hum »"));
		m_silFillers->setChecked(true);
		l->addWidget(m_silFillers);
		auto *row = new QHBoxLayout;
		auto *find = pill(T("Trouver"));
		m_silCut = pill(T("Tout couper"), "pill");
		m_silCut->setEnabled(false);
		row->addWidget(find);
		row->addWidget(m_silCut);
		l->addLayout(row);
		m_silInfo = hint(T("Rien n'est coupé avant que tu aies vu la liste."));
		l->addWidget(m_silInfo);
		m_silList = new QListWidget;
		m_silList->setMaximumHeight(110);
		m_silList->setVisible(false);
		l->addWidget(m_silList);
		connect(find, &QPushButton::clicked, this, &StudioMontage::findSilencesUi);
		connect(m_silCut, &QPushButton::clicked, this, [this] {
			cutRanges(m_silences, T("silences"));
			m_silences.clear();
			m_silList->clear();
			m_silList->setVisible(false);
			m_silCut->setEnabled(false);
		});
		connect(m_silList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
			const int i = it->data(Qt::UserRole).toInt();
			if (i >= 0 && i < m_silences.size()) {
				m_markIn = m_silences[i].a;
				m_markOut = m_silences[i].b;
				setPlayhead(std::max<qint64>(0, m_silences[i].a - 800));
			}
		});
	}

	// Editing by the text.
	l->addWidget(section(T("Monter par le texte")));
	l->addWidget(hint(T("Le film devient un texte : efface des mots, le film se coupe au même endroit.")));
	auto *textBtn = pill(T("Ouvrir le texte du film"), "pill");
	l->addWidget(textBtn);
	connect(textBtn, &QPushButton::clicked, this, &StudioMontage::openTextEdit);

	// Animated subtitles.
	l->addWidget(section(T("Sous-titres animés")));
	m_aiSubStyle = new QComboBox;
	for (const Named &n : subtitleStyles())
		m_aiSubStyle->addItem(T(n.name.toUtf8().constData()), n.id);
	m_aiSubStyle->setCurrentIndex(std::max(0, m_aiSubStyle->findData("pop")));
	l->addWidget(m_aiSubStyle);
	auto *subBtn = pill(T("Créer les sous-titres mot par mot"));
	l->addWidget(subBtn);
	connect(subBtn, &QPushButton::clicked, this, &StudioMontage::makeAnimatedSubtitles);
	connect(m_aiSubStyle, &QComboBox::currentIndexChanged, this, [this] {
		if (m_syncing || m_p.subtitles.isEmpty())
			return;
		snapshot();
		m_p.subtitleStyle = m_aiSubStyle->currentData().toString();
		m_p.burnSubtitles = true;
		changed(false);
	});

	// Search.
	l->addWidget(section(T("Rechercher")));
	m_search = new QLineEdit;
	m_search->setPlaceholderText(T("Un mot dit, un repère, un titre… (Ctrl+F)"));
	m_search->setClearButtonEnabled(true);
	l->addWidget(m_search);
	m_searchList = new QListWidget;
	m_searchList->setMaximumHeight(130);
	m_searchList->setVisible(false);
	l->addWidget(m_searchList);
	connect(m_search, &QLineEdit::textChanged, this, &StudioMontage::runSearch);
	connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
		const qint64 a = it->data(Qt::UserRole).toLongLong(), b = it->data(Qt::UserRole + 1).toLongLong();
		m_markIn = a;
		m_markOut = std::max(a + 200, b);
		setPlayhead(a);
		m_timeline->ensureVisible(a);
	});

	// Automatic angles.
	l->addWidget(section(T("Angle auto (multicam)")));
	{
		auto *f = new QFormLayout;
		f->setVerticalSpacing(3);
		m_anglePace = new QComboBox;
		m_anglePace->addItem(T("Calme (culte, conférence)"), "calme");
		m_anglePace->addItem(T("Normal"), "normal");
		m_anglePace->addItem(T("Vif (débat, podcast)"), "vif");
		m_anglePace->setCurrentIndex(1);
		f->addRow(T("Rythme"), m_anglePace);
		m_angleWide = new QComboBox;
		f->addRow(T("Plan large"), m_angleWide);
		l->addLayout(f);
		m_angleRange = new QCheckBox(T("Seulement entre l'entrée et la sortie (I / O)"));
		l->addWidget(m_angleRange);
		m_angleBtn = pill(T("Choisir les angles tout seul"), "pill");
		l->addWidget(m_angleBtn);
		m_angleInfo = hint(T("Le micro le plus fort donne la caméra ; quand personne ne parle, le plan large."));
		l->addWidget(m_angleInfo);
		connect(m_angleBtn, &QPushButton::clicked, this, &StudioMontage::autoAnglesUi);
	}

	// 9:16.
	l->addWidget(section(T("Version 9:16 (Reels, TikTok, Shorts)")));
	l->addWidget(hint(T("Le film entier en vertical : le cadre suit la personne qui parle, sous-titres pop.")));
	auto *vertBtn = pill(T("Créer la version 9:16"), "pill");
	l->addWidget(vertBtn);
	m_vertInfo = hint(QString());
	m_vertInfo->setVisible(false);
	l->addWidget(m_vertInfo);
	connect(vertBtn, &QPushButton::clicked, this, &StudioMontage::makeVerticalUi);
	l->addStretch();
	return scrollWrap(inner);
}

void StudioMontage::refreshAi()
{
	if (!m_aiWords)
		return;
	const QVector<TimelineWord> ws = timelineWords(m_p);
	int fillers = 0;
	for (const TimelineWord &w : ws)
		fillers += isFiller(w.text);
	if (ws.isEmpty())
		m_aiWords->setText(Transcriber::builtIn()
					   ? T("Pas encore de texte. Transcris le son : tout reste sur cet ordinateur.")
					   : T("Pas encore de texte. Les sous-titres du direct (.srt) ou un .srt importé servent de texte."));
	else
		m_aiWords->setText(T("%1 mots dans le film, dont %2 « euh ».").arg(ws.size()).arg(fillers));
	m_sttBtn->setVisible(Transcriber::builtIn());
	m_angleBtn->setEnabled(m_p.multicam());
	const QString keep = m_angleWide->currentData().toString();
	m_syncing = true;
	m_angleWide->clear();
	m_angleWide->addItem(T("Trouvé tout seul"), QString());
	for (const QString &id : std::as_const(m_p.angles))
		m_angleWide->addItem(m_p.angleName(id), id);
	m_angleWide->setCurrentIndex(std::max(0, m_angleWide->findData(keep)));
	m_aiSubStyle->setCurrentIndex(std::max(0, m_aiSubStyle->findData(animatedSubtitleStyle(m_p.subtitleStyle) ? m_p.subtitleStyle : m_aiSubStyle->currentData().toString())));
	m_syncing = false;
}

void StudioMontage::transcribeAll()
{
	if (!m_stt)
		m_stt = new Transcriber(this);
	if (!m_stt->modelReady()) {
		QMessageBox::information(this, T("Transcrire le son"),
					 T("Le modèle de reconnaissance se télécharge une fois (environ %1 Mo), puis tout se fait sur cet ordinateur. Relance quand il est prêt.")
						 .arg(142));
		m_stt->downloadModel();
		return;
	}
	QStringList ids;
	for (const Clip &c : std::as_const(m_p.clips))
		if (c.kind == "media" && isAudioTrack(c.track) && !ids.contains(c.mediaId))
			ids << c.mediaId;
	QProgressDialog dlg(T("Transcription du son…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(0);
	snapshot();
	for (int i = 0; i < ids.size(); ++i) {
		const Media *m = m_p.mediaById(ids[i]);
		if (!m)
			continue;
		const QVector<Word> ws = transcribeMedia(*m, [this](const float *pcm, size_t n) {
			QVector<Word> out;
			for (const Transcriber::TimedWord &w : m_stt->recogniseWords(pcm, n))
				out.push_back({w.a, w.b, w.text});
			return out;
		}, [&](double f) {
			dlg.setValue(int((i + f) / ids.size() * 1000));
			QCoreApplication::processEvents();
			return !dlg.wasCanceled();
		});
		if (dlg.wasCanceled())
			break;
		if (!ws.isEmpty())
			m_p.transcripts[ids[i]] = ws;
	}
	changed();
}

void StudioMontage::findSilencesUi()
{
	SilenceOptions o;
	o.thresholdDb = m_silThr->value();
	o.minMs = m_silMin->currentData().toInt();
	o.fillers = m_silFillers->isChecked();
	QProgressDialog dlg(T("Recherche des silences…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(400);
	m_silences = findSilences(m_p, o, [&](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	dlg.setValue(1000);
	m_silList->clear();
	qint64 total = 0;
	int sil = 0, euh = 0;
	for (int i = 0; i < m_silences.size(); ++i) {
		const Range &r = m_silences[i];
		total += r.length();
		(r.why == "euh" ? euh : sil)++;
		auto *it = new QListWidgetItem(QString("%1  ·  %2  ·  %3")
						       .arg(tc(r.a, m_p.fps).mid(3, 5), r.why == "euh" ? T("« euh »") : T("silence"))
						       .arg(QString::number(r.length() / 1000.0, 'f', 1) + " s"));
		it->setData(Qt::UserRole, i);
		m_silList->addItem(it);
	}
	m_silList->setVisible(!m_silences.isEmpty());
	m_silCut->setEnabled(!m_silences.isEmpty());
	m_silInfo->setText(m_silences.isEmpty() ? T("Aucun silence trop long : le rythme est bon.")
						: T("%1 silences et %2 « euh » : le film perd %3 (%4 → %5). Clique une ligne pour l'écouter.")
							  .arg(sil)
							  .arg(euh)
							  .arg(dur(total), dur(m_p.duration()), dur(m_p.duration() - total)));
}

void StudioMontage::cutRanges(const QVector<Range> &r, const QString &what)
{
	if (r.isEmpty())
		return;
	snapshot();
	const qint64 before = m_p.duration();
	const qint64 gone = removeRanges(m_p, r);
	m_markIn = m_markOut = -1;
	setPlayhead(std::min(m_ms, m_p.duration()));
	changed();
	m_status->setText(T("%1 coupés : %2 en moins (%3 → %4). Ctrl+Z pour revenir.")
				  .arg(what, dur(gone), dur(before), dur(m_p.duration())));
	refreshTextEdit();
}

void StudioMontage::openTextEdit()
{
	if (!m_textDlg) {
		m_textDlg = new QDialog(this);
		m_textDlg->setWindowTitle(T("Le texte du film"));
		m_textDlg->resize(900, 640);
		m_textDlg->setStyleSheet(
			"QDialog { background: #070b24; color: #e8eeff; }"
			"QLabel#dlgTitle { font-size: 22px; font-weight: 800; color: #ffffff; }"
			"QPushButton#pill { background: #142060; border: none; border-radius: 14px; padding: 8px 14px; color: #fff; font-weight: 600; }"
			"QPushButton#pill:hover { background: #1A2A7A; }"
			"QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 14px; padding: 8px 16px; color: #fff; font-weight: 700; }"
			"QLineEdit { background: #0d1640; border: 1px solid rgba(126,166,255,0.35); border-radius: 12px; padding: 6px 10px; color: #fff; }");
		auto *l = new QVBoxLayout(m_textDlg);
		auto *top = new QHBoxLayout;
		auto *title = new QLabel(T("Monter par le texte"));
		title->setObjectName("dlgTitle");
		top->addWidget(title);
		top->addStretch();
		auto *find = new QLineEdit;
		find->setPlaceholderText(T("Trouver dans le texte…"));
		find->setClearButtonEnabled(true);
		find->setFixedWidth(240);
		top->addWidget(find);
		l->addLayout(top);
		m_textInfo = hint(QString());
		l->addWidget(m_textInfo);
		m_textView = new QTextEdit;
		m_textView->setReadOnly(true);
		m_textView->setObjectName("textCut");
		m_textView->setStyleSheet("QTextEdit#textCut { background: #0a1233; color: #e8eeff; border: 1px solid rgba(126,166,255,0.25);"
					  " border-radius: 12px; padding: 14px; font-size: 17px; selection-background-color: #c0392b; }");
		l->addWidget(m_textView, 1);
		auto *row = new QHBoxLayout;
		auto *cut = pill(T("Couper les mots choisis (Suppr)"), "pill");
		auto *fillers = pill(T("Couper tous les « euh »"));
		auto *play = pill(T("▶ Écouter d'ici"));
		row->addWidget(play);
		row->addStretch();
		row->addWidget(fillers);
		row->addWidget(cut);
		l->addLayout(row);
		auto cutSel = [this] {
			const QTextCursor c = m_textView->textCursor();
			if (!c.hasSelection())
				return;
			int first = -1, last = -1;
			QTextCursor k(m_textView->document());
			for (int pos = c.selectionStart(); pos < c.selectionEnd(); ++pos) {
				k.setPosition(pos + 1);
				const int w = k.charFormat().property(QTextFormat::UserProperty).toInt() - 1;
				if (w >= 0) {
					first = first < 0 ? w : std::min(first, w);
					last = std::max(last, w);
				}
			}
			if (first >= 0)
				cutRanges(rangesForWords(m_textWords, first, last), T("Mots"));
		};
		connect(cut, &QPushButton::clicked, this, cutSel);
		auto *del = new QAction(m_textDlg);
		del->setShortcuts({QKeySequence::Delete, QKeySequence(Qt::Key_Backspace)});
		connect(del, &QAction::triggered, this, cutSel);
		m_textDlg->addAction(del);
		connect(fillers, &QPushButton::clicked, this, [this] { cutRanges(findFillers(m_p), T("« euh »")); });
		connect(play, &QPushButton::clicked, this, [this] {
			if (!m_playing)
				togglePlay();
		});
		connect(m_textView, &QTextEdit::cursorPositionChanged, this, [this] {
			const QTextCursor c = m_textView->textCursor();
			if (c.hasSelection())
				return;
			const int w = c.charFormat().property(QTextFormat::UserProperty).toInt() - 1;
			if (w >= 0 && w < m_textWords.size() && !m_playing)
				setPlayhead(m_textWords[w].a);
		});
		connect(find, &QLineEdit::returnPressed, this, [this, find] {
			if (!m_textView->find(find->text())) {
				m_textView->moveCursor(QTextCursor::Start);
				m_textView->find(find->text());
			}
		});
	}
	refreshTextEdit();
	m_textDlg->show();
	m_textDlg->raise();
}

void StudioMontage::refreshTextEdit()
{
	if (!m_textDlg || !m_textView)
		return;
	m_textWords = timelineWords(m_p);
	m_textHot = -2;
	m_textView->clear();
	QTextCursor c(m_textView->document());
	QTextCharFormat timeFmt;
	timeFmt.setForeground(QColor(126, 166, 255));
	timeFmt.setFontPointSize(10);
	QTextCharFormat pauseFmt;
	pauseFmt.setForeground(QColor(255, 255, 255, 90));
	for (int i = 0; i < m_textWords.size(); ++i) {
		const TimelineWord &w = m_textWords[i];
		const qint64 gap = i > 0 ? w.a - m_textWords[i - 1].b : w.a;
		if (i == 0 || gap > 1500) {
			if (i > 0)
				c.insertBlock();
			c.insertText(tc(w.a, m_p.fps).mid(3, 5) + "   ", timeFmt);
		} else if (gap > 600) {
			c.insertText(QString(" ·%1s· ").arg(gap / 1000.0, 0, 'f', 1), pauseFmt);
		} else {
			c.insertText(" ", QTextCharFormat());
		}
		QTextCharFormat f;
		f.setProperty(QTextFormat::UserProperty, i + 1);
		if (isFiller(w.text)) {
			f.setForeground(QColor(255, 196, 120));
			f.setFontStrikeOut(true);
		}
		c.insertText(w.text, f);
	}
	if (m_textWords.isEmpty())
		c.insertText(T("Le film n'a pas encore de texte. Transcris le son ou importe un .srt (onglet ✦ IA)."), pauseFmt);
	m_textInfo->setText(T("%1 mots · %2. Choisis des mots à la souris puis Suppr : le film se coupe là. Clique un mot pour y aller.")
				    .arg(m_textWords.size())
				    .arg(dur(m_p.duration())));
	m_textView->moveCursor(QTextCursor::Start);
	setPlayhead(m_ms);
}

void StudioMontage::makeAnimatedSubtitles()
{
	const QVector<TimelineWord> ws = timelineWords(m_p);
	if (ws.isEmpty()) {
		m_aiWords->setText(T("Il faut d'abord le texte du film (transcription ou .srt)."));
		return;
	}
	snapshot();
	const bool tall = m_p.height > m_p.width;
	const QString style = m_aiSubStyle->currentData().toString();
	m_p.subtitles = subtitlesFromWords(ws, style == "pop" ? 16 : (tall ? 24 : 34), style == "pop" ? 1800 : 3200);
	m_p.subtitleStyle = style;
	m_p.burnSubtitles = true;
	changed();
	m_status->setText(T("%1 sous-titres créés, animés mot par mot (%2).").arg(m_p.subtitles.size()).arg(m_aiSubStyle->currentText()));
}

void StudioMontage::runSearch()
{
	m_searchList->clear();
	const QString q = m_search->text();
	if (foldText(q).size() < 2) {
		m_searchList->setVisible(false);
		return;
	}
	static const QHash<QString, QString> icons = {{"parole", "🗣"}, {"repere", "★"}, {"titre", "T"}, {"sous-titre", "≡"}, {"media", "▣"}};
	for (const SearchHit &h : search(m_p, q)) {
		auto *it = new QListWidgetItem(QString("%1  %2  %3").arg(icons.value(h.kind), tc(h.ms, m_p.fps).mid(3, 5), h.text));
		it->setData(Qt::UserRole, h.ms);
		it->setData(Qt::UserRole + 1, h.endMs);
		it->setToolTip(h.text);
		m_searchList->addItem(it);
	}
	if (m_searchList->count() == 0)
		m_searchList->addItem(T("Rien trouvé."));
	m_searchList->setVisible(true);
}

void StudioMontage::autoAnglesUi()
{
	if (!m_p.multicam())
		return;
	AngleOptions o;
	o.pace = m_anglePace->currentData().toString();
	o.applyPace();
	o.wideAngle = m_angleWide->currentData().toString();
	qint64 a = 0, b = m_p.duration();
	if (m_angleRange->isChecked() && m_markIn >= 0 && m_markOut > m_markIn) {
		a = m_markIn;
		b = m_markOut;
	}
	QProgressDialog dlg(T("Écoute des micros et choix des angles…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(400);
	QString mode;
	const QVector<AngleCut> plan = planAngles(m_p, a, b, o, &mode, [&](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	dlg.setValue(1000);
	if (plan.isEmpty())
		return;
	snapshot();
	const int n = applyAngles(m_p, plan, a, b);
	changed();
	refreshMulticam();
	QMap<QString, int> count;
	for (const AngleCut &c : plan)
		count[m_p.angleName(c.mediaId)]++;
	QStringList parts;
	for (auto it = count.begin(); it != count.end(); ++it)
		parts << QString("%1 ×%2").arg(it.key()).arg(it.value());
	m_angleInfo->setText(T("%1 changements de plan, choisis %2. %3. Tout se retouche à la main, Ctrl+Z pour revenir.")
				     .arg(n)
				     .arg(mode == "voix" ? T("d'après les micros des caméras") : T("d'après qui bouge à l'image (les micros entendent tous la même chose)"))
				     .arg(parts.join(", ")));
}

void StudioMontage::makeVerticalUi()
{
	QProgressDialog dlg(T("Recadrage 9:16 : on suit la personne…"), T("Arrêter"), 0, 1000, this);
	dlg.setWindowModality(Qt::WindowModal);
	dlg.setMinimumDuration(300);
	Project q = verticalVersion(m_p, [&](double f) {
		dlg.setValue(int(f * 1000));
		QCoreApplication::processEvents();
		return !dlg.wasCanceled();
	});
	dlg.setValue(1000);
	if (dlg.wasCanceled())
		return;
	const QFileInfo fi(m_file);
	const QString dir = m_file.isEmpty() ? projectsFolder() : fi.absolutePath();
	const QString base = m_file.isEmpty() ? (m_p.name.isEmpty() ? T("Montage") : m_p.name) : fi.completeBaseName();
	const QString f = QString("%1/%2 9x16.studiomontage").arg(dir, base);
	if (!q.save(f))
		return;
	m_lastVertical = f;
	m_vertInfo->setVisible(true);
	m_vertInfo->setText(T("Version 9:16 enregistrée à côté du projet : « %1 ». Elle s'ouvre comme un projet normal.")
				    .arg(QFileInfo(f).fileName()));
	if (QMessageBox::question(this, T("Version 9:16"), T("La version 9:16 est prête. L'ouvrir maintenant ?")) == QMessageBox::Yes) {
		saveProject();
		loadProjectFile(f);
	}
}

#include "studiomontage.moc"
