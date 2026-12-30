#include "cameraformatdialog.h"
#include "core/guests.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QButtonGroup>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace {
QLabel *tlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

void clear(QLayout *l)
{
	while (QLayoutItem *it = l->takeAt(0)) {
		delete it->widget();
		delete it;
	}
}

QPushButton *pill(const QString &text)
{
	auto *b = new QPushButton(text);
	b->setObjectName("pill");
	b->setCheckable(true);
	b->setCursor(Qt::PointingHandCursor);
	return b;
}
} // namespace

bool CameraFormatDialog::offers(obs_source_t *source)
{
	return source && camformat::isCamera(source);
}

CameraFormatDialog::CameraFormatDialog(obs_source_t *source, QWidget *parent)
	: QDialog(parent), m_source(obs_source_get_ref(source))
{
	setWindowTitle(T("Qualité de l'image"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#h2 { font-family: "Sora"; font-size: 13px; font-weight: 700; color: #9FB4E6; letter-spacing: 1px; }
QLabel#big { font-family: "Sora"; font-size: 17px; font-weight: 600; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#screen { background: #000; border-radius: 14px; }
QPushButton#pill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 8px 14px; }
QPushButton#pill:hover { border-color: #7EA6FF; }
QPushButton#pill:checked { background: #1A5BFF; border-color: #1A5BFF; font-weight: 700; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 11px 16px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 11px 16px; }
)");
	resize(1120, 640);
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(18);

	auto *left = new QVBoxLayout;
	left->addWidget(tlbl(QString(T("Qualité · <b>%1</b>")).arg(QString::fromUtf8(obs_source_get_name(source)).toHtmlEscaped()),
			     "h1"));
	auto *screen = new QFrame;
	screen->setObjectName("screen");
	auto *sl = new QVBoxLayout(screen);
	sl->setContentsMargins(4, 4, 4, 4);
	auto *display = new SourceDisplay;
	display->setSource(source);
	sl->addWidget(display);
	left->addWidget(screen, 1);
	m_received = tlbl("", "big");
	left->addWidget(m_received);
	root->addLayout(left, 3);

	auto *card = new QFrame;
	card->setObjectName("card");
	card->setMinimumWidth(420);
	auto *cv = new QVBoxLayout(card);
	cv->setContentsMargins(18, 16, 18, 18);
	cv->setSpacing(10);
	cv->addWidget(tlbl(T("RÉSOLUTION"), "h2"));
	auto *sizesBox = new QWidget;
	auto *sizesGrid = new QVBoxLayout(sizesBox);
	sizesGrid->setContentsMargins(0, 0, 0, 0);
	m_sizes = new QHBoxLayout; // rebuilt as a column of pills (see load)
	sizesGrid->addLayout(m_sizes);
	cv->addWidget(sizesBox);
	cv->addSpacing(6);
	cv->addWidget(tlbl(T("IMAGES PAR SECONDE"), "h2"));
	m_rates = new QHBoxLayout;
	m_rates->setSpacing(8);
	cv->addLayout(m_rates);
	cv->addSpacing(6);
	m_note = tlbl("", "muted");
	cv->addWidget(m_note);
	cv->addStretch(1);
	m_state = tlbl("", "muted");
	cv->addWidget(m_state);
	auto *buttons = new QHBoxLayout;
	auto *best = new QPushButton(T("Recommandé (1080p)"));
	best->setObjectName("ghost");
	auto *ok = new QPushButton(T("Terminé"));
	ok->setObjectName("primary");
	buttons->addWidget(best);
	buttons->addStretch(1);
	buttons->addWidget(ok);
	cv->addLayout(buttons);
	root->addWidget(card, 2);

	m_sizeGroup = new QButtonGroup(this);
	m_rateGroup = new QButtonGroup(this);
	connect(best, &QPushButton::clicked, this, [this] {
		camformat::applyBest(m_source);
		load();
	});
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	m_timer = new QTimer(this);
	connect(m_timer, &QTimer::timeout, this, [this] {
		showReceived();
		// A phone that connects meanwhile tells what its camera can do.
		if (camformat::kindOf(m_source) == camformat::Kind::Phone) {
			const auto now = camformat::modes(m_source);
			if (now.size() != m_modes.size() || (!now.isEmpty() && !m_modes.isEmpty() &&
							      now.first().height != m_modes.first().height))
				load();
		}
	});
	m_timer->start(700);
	load();
}

CameraFormatDialog::~CameraFormatDialog()
{
	obs_source_release(m_source);
}

void CameraFormatDialog::load()
{
	const camformat::Kind kind = camformat::kindOf(m_source);
	m_modes = camformat::modes(m_source);
	const bool phoneWaiting = kind == camformat::Kind::Phone && m_modes.isEmpty();
	if (phoneWaiting)
		m_modes = camformat::phoneDefaults();
	m_note->setText(camformat::note(m_source, phoneWaiting ? QVector<camformat::Mode>() : m_modes));

	// The sizes: one pill each, in a wrapped column (up to 3 a row).
	clear(m_sizes);
	for (QAbstractButton *b : m_sizeGroup->buttons())
		m_sizeGroup->removeButton(b);
	auto *grid = new QWidget;
	auto *g = new QGridLayout(grid);
	g->setContentsMargins(0, 0, 0, 0);
	g->setSpacing(8);
	const camformat::Choice c = camformat::chosen(m_source);
	m_mode = -1;
	for (int i = 0; i < m_modes.size(); ++i) {
		const auto &m = m_modes[i];
		auto *b = pill(camformat::label(m.width, m.height));
		m_sizeGroup->addButton(b, i);
		g->addWidget(b, i / 2, i % 2);
		if (!c.automatic && m.width == c.width && m.height == c.height)
			m_mode = i;
		connect(b, &QPushButton::clicked, this, [this, i] {
			// Keep the frames per second when the new size has them.
			double fps = camformat::chosen(m_source).fps;
			bool has = false;
			for (const auto &r : m_modes[i].rates)
				has = has || std::fabs(r.fps - fps) < 0.02;
			choose(i, has ? fps : 0);
		});
	}
	m_sizes->addWidget(grid);
	if (m_mode >= 0)
		m_sizeGroup->button(m_mode)->setChecked(true);
	const bool fixed = kind == camformat::Kind::Fixed || (m_modes.isEmpty() && !phoneWaiting);
	m_state->setText(fixed ? T("Rien à régler ici pour cette source.")
			 : c.automatic ? T("Pour l'instant, l'appareil choisit lui-même son format. Choisissez-en un ci-dessus.")
				       : T("Appliqué tout de suite, à l'antenne aussi, et gardé pour les prochaines fois."));
	fillRates();
	showReceived();
}

void CameraFormatDialog::fillRates()
{
	clear(m_rates);
	for (QAbstractButton *b : m_rateGroup->buttons())
		m_rateGroup->removeButton(b);
	if (m_mode < 0 || m_mode >= m_modes.size()) {
		m_rates->addWidget(tlbl(m_modes.isEmpty() ? QString("—") : T("Choisissez d'abord une résolution."), "muted"));
		return;
	}
	const camformat::Choice c = camformat::chosen(m_source);
	const auto &rates = m_modes[m_mode].rates;
	for (int i = 0; i < rates.size(); ++i) {
		auto *b = pill(camformat::fpsLabel(rates[i].fps));
		m_rateGroup->addButton(b, i);
		m_rates->addWidget(b);
		b->setChecked(std::fabs(rates[i].fps - c.fps) < 0.02);
		const double f = rates[i].fps;
		connect(b, &QPushButton::clicked, this, [this, f] { choose(m_mode, f); });
	}
	m_rates->addStretch(1);
}

void CameraFormatDialog::choose(int mode, double fps)
{
	if (mode < 0 || mode >= m_modes.size())
		return;
	const auto &m = m_modes[mode];
	if (!camformat::apply(m_source, m.width, m.height, fps)) {
		m_state->setText(T("L'appareil a refusé ce format. Essayez-en un autre."));
		return;
	}
	m_mode = mode;
	load();
}

void CameraFormatDialog::showReceived()
{
	const uint32_t w = obs_source_get_width(m_source), h = obs_source_get_height(m_source);
	QString fps;
	if (camformat::kindOf(m_source) == camformat::Kind::Phone && GuestHub::instance()) {
		obs_data_t *s = obs_source_get_settings(m_source);
		const QString room = QString::fromUtf8(obs_data_get_string(s, "room"));
		obs_data_release(s);
		for (const GuestHub::Info &g : GuestHub::instance()->guests())
			if (g.room == room && g.fps > 0)
				fps = " · " + camformat::fpsLabel(g.fps) + T(" i/s");
	} else {
		const camformat::Choice c = camformat::chosen(m_source);
		if (!c.automatic && c.fps > 0)
			fps = " · " + camformat::fpsLabel(c.fps) + T(" i/s");
	}
	m_received->setText(w && h ? QString(T("Reçu maintenant : %1%2")).arg(camformat::label(int(w), int(h)), fps)
				   : T("Pas d'image reçue pour l'instant."));
}
