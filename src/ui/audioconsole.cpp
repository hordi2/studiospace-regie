#include "audioconsole.h"
#include "i18n.h"
#include "core/audiomixer.h"
#include "core/sourcecatalog.h"
#include "theme.h"
#include "vumeter.h"
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	return l;
}

static QString dbText(float db)
{
	if (db <= -60.0f)
		return "−∞ dB";
	QString s = QString::number(db, 'f', 1).replace('.', ',');
	if (db > 0.05f)
		s.prepend('+');
	return s.replace('-', QChar(0x2212)) + " dB";
}

AudioConsole::AudioConsole(AudioMixer *mixer, QWidget *parent) : QDialog(parent), m_mixer(mixer)
{
	setWindowTitle(T("Console audio"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#strip { background: #0D1846; border-radius: 16px; }
QFrame#master { background: #0D1846; border: 2px solid #1A5BFF; border-radius: 16px; }
QLabel#stripName { font-weight: 700; font-size: 13px; }
QLabel#db { font-size: 12px; color: #7EA6FF; }
QSlider::groove:vertical { width: 6px; background: rgba(126,166,255,0.25); border-radius: 3px; }
QSlider::sub-page:vertical { background: rgba(126,166,255,0.25); border-radius: 3px; }
QSlider::add-page:vertical { background: #1A5BFF; border-radius: 3px; }
QSlider::handle:vertical { background: white; height: 12px; width: 28px; margin: 0 -11px; border-radius: 6px; }
QPushButton#mute, QPushButton#listen, QPushButton#fx { background-color: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 11px; padding: 4px 8px; font-weight: 600; font-size: 11px; }
QPushButton#mute:checked { background-color: #FF3D57; border-color: #FF3D57; }
QPushButton#listen:checked { background-color: #7EA6FF; border-color: #7EA6FF; color: #070B24; }
QPushButton#fx:checked { background-color: #1A5BFF; border-color: #1A5BFF; }
QPushButton#remove { background: transparent; border: none; color: rgba(255,255,255,0.45); font-size: 11px; }
QPushButton#remove:hover { color: #FF3D57; }
QScrollArea { background: transparent; border: none; }
)");
	resize(1240, 660);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(lbl(T("Console <b>audio</b>"), "h1"));
	head->addStretch();
	head->addWidget(lbl(T("Les micros sont toujours dans le mix · le son d'un plan suit l'image"), "muted"));
	root->addLayout(head);

	auto *body = new QHBoxLayout;
	body->setSpacing(14);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *stripsHost = new QWidget;
	stripsHost->setObjectName("stripsHost");
	stripsHost->setStyleSheet("QWidget#stripsHost { background: transparent; }");
	m_strips = new QHBoxLayout(stripsHost);
	m_strips->setContentsMargins(0, 0, 0, 0);
	m_strips->setSpacing(10);
	scroll->setWidget(stripsHost);
	body->addWidget(scroll, 1);

	// Master strip: what goes to the stream and the recording.
	auto *master = new QFrame;
	master->setObjectName("master");
	master->setFixedWidth(150);
	auto *mv = new QVBoxLayout(master);
	mv->setContentsMargins(14, 14, 14, 14);
	mv->addWidget(lbl(T("SORTIE"), "eyebrow"));
	auto *sub = lbl(T("Direct et enregistrement"), "muted");
	sub->setWordWrap(true);
	mv->addWidget(sub);
	m_master = new VuMeter;
	m_master->setMinimumWidth(30);
	mv->addWidget(m_master, 1, Qt::AlignHCenter);
	m_masterDb = lbl(T("−∞ dB"), "db");
	m_masterDb->setAlignment(Qt::AlignHCenter);
	mv->addWidget(m_masterDb);
	body->addWidget(master);
	root->addLayout(body, 1);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] {
		const float db = m_mixer->masterPeakDb();
		m_master->setLevelDb(db);
		m_masterDb->setText(dbText(db) + (db > -1.0f ? "  ⚠" : ""));
	});
	timer->start(50);

	connect(m_mixer, &AudioMixer::changed, this, &AudioConsole::rebuild);
	rebuild();
}

void AudioConsole::rebuild()
{
	while (QLayoutItem *it = m_strips->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	for (const AudioMixer::Strip &s : m_mixer->strips())
		m_strips->addWidget(makeStrip(s.source, s.name, s.kind, s.micIndex));

	auto *add = new QPushButton(T("+\nMicro"));
	add->setObjectName("addTile");
	add->setFixedWidth(120);
	add->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	add->setCursor(Qt::PointingHandCursor);
	connect(add, &QPushButton::clicked, this, &AudioConsole::addMicMenu);
	m_strips->addWidget(add);
	m_strips->addStretch(1);
}

QWidget *AudioConsole::makeStrip(obs_source_t *src, const QString &name, const QString &kind, int micIndex)
{
	auto *f = new QFrame;
	f->setObjectName("strip");
	f->setFixedWidth(150);
	auto *v = new QVBoxLayout(f);
	v->setContentsMargins(12, 12, 12, 10);
	v->setSpacing(6);
	auto *n = lbl(name, "stripName");
	n->setToolTip(name);
	v->addWidget(n);
	v->addWidget(lbl(kind, "muted"));

	auto *row = new QHBoxLayout;
	row->setSpacing(10);
	auto *meter = new VuMeter;
	meter->attach(src);
	row->addStretch();
	row->addWidget(meter);
	auto *fader = new QSlider(Qt::Vertical);
	fader->setRange(-600, 100); // tenths of dB
	fader->setValue(int(std::lround(std::max(-60.0f, AudioMixer::volumeDb(src)) * 10)));
	fader->setMinimumHeight(220);
	row->addWidget(fader);
	row->addStretch();
	v->addLayout(row, 1);

	auto *db = lbl(dbText(fader->value() / 10.0f), "db");
	db->setAlignment(Qt::AlignHCenter);
	v->addWidget(db);
	connect(fader, &QSlider::valueChanged, this, [src, db](int t) {
		AudioMixer::setVolumeDb(src, t / 10.0f);
		db->setText(dbText(t / 10.0f));
	});

	auto *btns = new QHBoxLayout;
	btns->setSpacing(6);
	auto *mute = new QPushButton(T("Muet"));
	mute->setObjectName("mute");
	mute->setCheckable(true);
	mute->setChecked(obs_source_muted(src));
	connect(mute, &QPushButton::toggled, this, [src](bool on) { obs_source_set_muted(src, on); });
	auto *listen = new QPushButton(T("Écoute"));
	listen->setObjectName("listen");
	listen->setCheckable(true);
	listen->setChecked(AudioMixer::listening(src));
	listen->setToolTip(T("Entendre cette piste dans le casque de la régie"));
	connect(listen, &QPushButton::toggled, this, [src](bool on) { AudioMixer::setListening(src, on); });
	btns->addWidget(mute);
	btns->addWidget(listen);
	v->addLayout(btns);

	for (int e = 0; e < AudioMixer::EffectCount; ++e) {
		auto *fx = new QPushButton(AudioMixer::effectLabel(AudioMixer::Effect(e)));
		fx->setObjectName("fx");
		fx->setCheckable(true);
		fx->setChecked(AudioMixer::hasEffect(src, AudioMixer::Effect(e)));
		connect(fx, &QPushButton::toggled, this,
			[src, e](bool on) { AudioMixer::setEffect(src, AudioMixer::Effect(e), on); });
		v->addWidget(fx);
	}

	if (micIndex >= 0) {
		auto *rm = new QPushButton(T("Retirer le micro"));
		rm->setObjectName("remove");
		rm->setCursor(Qt::PointingHandCursor);
		connect(rm, &QPushButton::clicked, this, [this, micIndex] {
			QTimer::singleShot(0, m_mixer, [m = m_mixer, micIndex] { m->removeMic(micIndex); });
		});
		v->addWidget(rm);
	} else {
		auto *note = lbl(T("Entendu quand le plan est à l'antenne"), "muted");
		note->setStyleSheet("font-size: 10px;");
		note->setWordWrap(true);
		v->addWidget(note);
	}
	return f;
}

void AudioConsole::addMicMenu()
{
	QMenu menu(this);
	const SourceCategory c = catalog::micCategory();
	const auto list = catalog::devices(c);
	for (const SourceDevice &d : list) {
		menu.addAction(d.name, this, [this, d] {
			QString name = d.name;
			if (name.size() > 28)
				name = name.left(27) + "…";
			m_mixer->addMic(name, d.value);
		});
	}
	if (list.isEmpty()) {
		auto *a = menu.addAction(c.sourceId.isEmpty() ? c.missing : T("Aucun micro trouvé. Branchez-le puis réessayez."));
		a->setEnabled(false);
	}
	menu.exec(QCursor::pos());
}
