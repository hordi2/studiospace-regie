#include "phonemonitor.h"
#include "core/broadcaster.h"
#include "core/vertical.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QEvent>
#include <cmath>
#include <algorithm>

namespace {
const char *kStyle = R"(
QFrame#phoneShell { background: #000; border: 3px solid #1A5BFF; border-radius: 22px; }
QPushButton#phoneOn { border-radius: 9px; padding: 2px 9px; font-size: 10px; font-weight: 800; letter-spacing: 1px;
  background: rgba(255,255,255,0.08); color: rgba(255,255,255,0.75); border: 1px solid rgba(255,255,255,0.14); }
QPushButton#phoneOn:checked { background: #FF3D57; color: white; border-color: #FF3D57; }
QPushButton#phoneTool { background: transparent; border: none; color: white; font-size: 14px; min-width: 22px; }
QPushButton#phoneTool:hover { background: rgba(255,255,255,0.10); border-radius: 6px; }
)";
}

PhoneMonitor::PhoneMonitor(Vertical *vertical, Broadcaster *broadcaster, QWidget *parent)
	: QFrame(parent), m_vertical(vertical), m_broadcaster(broadcaster)
{
	setObjectName("panel");
	setStyleSheet(kStyle);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(10, 8, 10, 8);
	v->setSpacing(6);
	auto *head = new QHBoxLayout;
	head->setSpacing(4);
	auto *title = new QLabel(T("9:16 · TÉLÉPHONE"));
	title->setObjectName("eyebrow");
	title->setToolTip(T("Ce que voient TikTok, Reels et Shorts, en même temps que le 16:9."));
	head->addWidget(title);
	head->addStretch();
	m_onOff = new QPushButton;
	m_onOff->setObjectName("phoneOn");
	m_onOff->setCheckable(true);
	m_onOff->setCursor(Qt::PointingHandCursor);
	head->addWidget(m_onOff);
	auto *gear = new QPushButton(QStringLiteral("⚙"));
	gear->setObjectName("phoneTool");
	gear->setCursor(Qt::PointingHandCursor);
	gear->setToolTip(T("Réglages du format vertical : diffusion, enregistrement, autres formats"));
	auto *close = new QPushButton(QStringLiteral("×"));
	close->setObjectName("phoneTool");
	close->setCursor(Qt::PointingHandCursor);
	close->setToolTip(T("Masquer l'écran 9:16 (il revient avec le bouton 9:16 du panneau des transitions)"));
	head->addWidget(gear);
	head->addWidget(close);
	v->addLayout(head);

	// The phone keeps 9:16 whatever room it gets: placed by hand in the stage.
	m_stage = new QWidget;
	m_stage->setMinimumSize(90, 160);
	m_stage->installEventFilter(this);
	m_phone = new QFrame(m_stage);
	m_phone->setObjectName("phoneShell");
	auto *pv = new QVBoxLayout(m_phone);
	pv->setContentsMargins(6, 6, 6, 6);
	m_display = new SourceDisplay;
	m_display->setBaseSize(vertical->width(), vertical->height());
	m_display->setSource(vertical->source());
	pv->addWidget(m_display);
	v->addWidget(m_stage, 1);

	auto *fr = new QHBoxLayout;
	fr->setSpacing(6);
	auto *fl = new QLabel(T("Cadrage"));
	fl->setObjectName("muted");
	m_framing = new QSlider(Qt::Horizontal);
	m_framing->setRange(0, 100);
	m_framing->setToolTip(T("Quelle partie de l'image 16:9 garder : à gauche, au centre ou à droite"));
	fr->addWidget(fl);
	fr->addWidget(m_framing, 1);
	v->addLayout(fr);
	m_info = new QLabel;
	m_info->setObjectName("muted");
	m_info->setWordWrap(true);
	m_info->setStyleSheet("font-size:11px;");
	v->addWidget(m_info);

	for (QWidget *w : findChildren<QWidget *>())
		if (qobject_cast<QPushButton *>(w) || qobject_cast<QSlider *>(w))
			w->setFocusPolicy(Qt::NoFocus);
	connect(m_onOff, &QPushButton::toggled, this, [this](bool on) {
		if (on != m_vertical->enabled())
			m_vertical->setEnabled(on);
		refresh();
	});
	connect(m_framing, &QSlider::valueChanged, this, [this](int x) { m_vertical->setFraming(x / 100.0); });
	connect(gear, &QPushButton::clicked, this, &PhoneMonitor::settingsWanted);
	connect(close, &QPushButton::clicked, this, &PhoneMonitor::hideWanted);
	connect(vertical, &Vertical::changed, this, &PhoneMonitor::refresh);
	connect(broadcaster, &Broadcaster::stateChanged, this, &PhoneMonitor::refresh);
	refresh();
}

QSize PhoneMonitor::sizeHint() const
{
	return {230, 460};
}

void PhoneMonitor::refresh()
{
	const bool on = m_vertical->enabled();
	const bool busy = m_broadcaster->streaming() || m_broadcaster->recording();
	{
		const QSignalBlocker b(m_onOff);
		m_onOff->setChecked(on);
	}
	m_onOff->setText(on ? T("● ACTIF") : T("○ ARRÊTÉ"));
	// Like in the 9:16 settings: the vertical output cannot start or stop during a live or a recording.
	m_onOff->setEnabled(!busy);
	m_onOff->setToolTip(busy ? T("Pendant le direct ou l'enregistrement, le format vertical ne peut pas être allumé ou éteint.")
			    : on  ? T("L'image verticale est fabriquée : vos destinations 9:16 la reçoivent. Cliquez pour l'arrêter.")
				  : T("Aperçu seulement. Cliquez pour fabriquer l'image verticale (destinations 9:16, enregistrement)."));
	m_info->setText(on ? T("Envoyée aux destinations 9:16.") : T("Aperçu : l'image verticale n'est envoyée nulle part."));
	if (!m_framing->isSliderDown()) {
		const QSignalBlocker b(m_framing);
		m_framing->setValue(int(std::lround(m_vertical->framing() * 100)));
	}
}

bool PhoneMonitor::eventFilter(QObject *o, QEvent *e)
{
	if (o == m_stage && (e->type() == QEvent::Resize || e->type() == QEvent::Show))
		placePhone();
	return QFrame::eventFilter(o, e);
}

void PhoneMonitor::placePhone()
{
	const QSize room = m_stage->size();
	// Inside 9:16 + the 6 px margins and the 3 px border on each side.
	const int pad = 18;
	int h = room.height();
	int w = (h - pad) * 9 / 16 + pad;
	if (w > room.width()) {
		w = room.width();
		h = (w - pad) * 16 / 9 + pad;
	}
	m_phone->setGeometry((room.width() - w) / 2, (room.height() - h) / 2, w, h);
}
