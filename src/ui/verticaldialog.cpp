#include "verticaldialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include "core/broadcaster.h"
#include "core/vertical.h"
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

static QLabel *vlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

VerticalDialog::VerticalDialog(Vertical *v, Broadcaster *b, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(T("Format vertical 9:16"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#phone { background: #000; border: 3px solid #1A5BFF; border-radius: 26px; }
QPushButton#preset { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 8px 14px; font-weight: 600; }
QPushButton#preset:hover { border-color: #7EA6FF; }
)");
	resize(980, 760);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(vlbl(T("Format <b>vertical</b> 9:16"), "h1"));
	head->addStretch();
	head->addWidget(vlbl(T("TikTok, Reels, Shorts · en même temps que le 16:9"), "muted"));
	root->addLayout(head);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(18);

	// Left: the tall picture, live, in a phone-shaped frame.
	auto *phone = new QFrame;
	phone->setObjectName("phone");
	const int pw = 320, ph = pw * 16 / 9;
	phone->setFixedSize(pw + 16, ph + 16);
	auto *pv = new QVBoxLayout(phone);
	pv->setContentsMargins(8, 8, 8, 8);
	auto *display = new SourceDisplay;
	display->setFixedSize(pw, ph);
	display->setBaseSize(v->width(), v->height());
	display->setSource(v->source());
	pv->addWidget(display);
	cols->addWidget(phone, 0, Qt::AlignTop);

	// Right: settings.
	auto *card = new QFrame;
	card->setObjectName("card");
	auto *cv = new QVBoxLayout(card);
	cv->setContentsMargins(20, 16, 20, 16);
	cv->setSpacing(12);
	cv->addWidget(vlbl(T("FORMAT VERTICAL"), "eyebrow"));
	auto *on = new QCheckBox(T("Fabriquer l'image verticale en même temps"));
	on->setChecked(v->enabled());
	on->setEnabled(!b->streaming() && !b->recording());
	connect(on, &QCheckBox::toggled, this, [v](bool c) { v->setEnabled(c); });
	cv->addWidget(on);
	auto *why = vlbl(T("Elle utilise un peu plus l'ordinateur. Elle s'allume toute seule si une destination ou "
			   "l'enregistrement en a besoin."),
			 "muted");
	why->setWordWrap(true);
	cv->addWidget(why);

	cv->addSpacing(8);
	cv->addWidget(vlbl(T("CADRAGE"), "eyebrow"));
	auto *help = vlbl(T("L'image verticale garde une bande du programme. Choisissez laquelle."), "muted");
	help->setWordWrap(true);
	cv->addWidget(help);
	auto *slider = new QSlider(Qt::Horizontal);
	slider->setRange(0, 100);
	slider->setValue(int(v->framing() * 100));
	connect(slider, &QSlider::valueChanged, this, [v](int x) { v->setFraming(x / 100.0); });
	auto *sl = new QHBoxLayout;
	sl->addWidget(vlbl(T("Gauche"), "muted"));
	sl->addWidget(slider, 1);
	sl->addWidget(vlbl(T("Droite"), "muted"));
	cv->addLayout(sl);
	auto *presets = new QHBoxLayout;
	for (auto [label, x] : {std::pair{T("◀  Gauche"), 0}, std::pair{T("Centre"), 50}, std::pair{T("Droite  ▶"), 100}}) {
		auto *p = new QPushButton(label);
		p->setObjectName("preset");
		p->setCursor(Qt::PointingHandCursor);
		connect(p, &QPushButton::clicked, slider, [slider, x] { slider->setValue(x); });
		presets->addWidget(p);
	}
	presets->addStretch();
	cv->addLayout(presets);

	cv->addSpacing(8);
	cv->addWidget(vlbl(T("OÙ VA L'IMAGE VERTICALE"), "eyebrow"));
	auto *rec = new QCheckBox(T("Enregistrer aussi en vertical (un 2e fichier)"));
	rec->setChecked(b->recordVertical());
	rec->setEnabled(!b->recording());
	connect(rec, &QCheckBox::toggled, this, [b](bool c) {
		b->setRecordVertical(c);
		emit b->stateChanged();
	});
	cv->addWidget(rec);
	auto *dest = vlbl(T("Pour le direct : dans Diffusion, choisissez « Vertical 9:16 » sur la destination (TikTok "
			    "l'est déjà)."),
			  "muted");
	dest->setWordWrap(true);
	cv->addWidget(dest);
	auto *gfx = vlbl(T("L'habillage se replace tout seul pour l'image haute. Pour une image importée en plein "
			   "écran, préparez-en une version en 1080×1920."),
			 "muted");
	gfx->setWordWrap(true);
	cv->addWidget(gfx);
	cv->addStretch();
	cols->addWidget(card, 1);
	root->addLayout(cols, 1);

	auto *foot = new QHBoxLayout;
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);
}
