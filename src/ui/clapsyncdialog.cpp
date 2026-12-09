#include "clapsyncdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/audiomixer.h"
#include "core/clapsync.h"
#include "core/engine.h"
#include "core/studio.h"
#include <obs.h>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

static QLabel *clbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

ClapSyncDialog::ClapSyncDialog(Studio *studio, AudioMixer *mixer, Engine *engine, QWidget *parent)
	: QDialog(parent), m_studio(studio), m_mixer(mixer), m_sync(new ClapSync(engine, this))
{
	setWindowTitle(T("Synchro au clap"));
	setStyleSheet(theme::styleSheet() + QString(R"(
QDialog { background: %1; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#big { font-family: "Sora"; font-size: 28px; font-weight: 600; }
QComboBox { background: %2; color: white; border: 1px solid rgba(255,255,255,0.28); border-radius: 10px; padding: 5px 10px; }
QComboBox QAbstractItemView { background: %2; color: white; selection-background-color: #1A5BFF; }
QCheckBox { color: white; spacing: 8px; }
QFrame#res { background: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.14); border-radius: 12px; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 15px; padding: 8px 18px; font-weight: 700; color: #fff; }
QPushButton#pillPrimary:disabled { background: #142060; color: #4A5590; }
)").arg(theme::Night.name(), theme::NightLight.name()));
	resize(620, 560);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(22, 20, 22, 18);
	v->setSpacing(12);
	v->addWidget(clbl(T("Synchro <b>au clap</b>"), "h1"));
	v->addWidget(clbl(T("Tapez une fois dans vos mains devant la caméra : chaque micro reçoit le bon décalage, "
			    "et le son colle aux lèvres."),
			  "muted"));
	v->addWidget(clbl(T("CAMÉRA DE RÉFÉRENCE"), "micro"));
	m_camera = new QComboBox;
	const auto &shots = m_studio->shots();
	for (int i = 0; i < shots.size(); ++i)
		if (shots[i].input && shots[i].layout.zoom <= 1.01 && shots[i].layout.kind == "single")
			m_camera->addItem(shots[i].name, i);
	v->addWidget(m_camera);
	v->addWidget(clbl(T("MICROS À CALER"), "micro"));
	for (const AudioMixer::Strip &s : m_mixer->strips()) {
		if (s.micIndex < 0)
			continue;
		auto *c = new QCheckBox(s.name);
		c->setChecked(true);
		v->addWidget(c);
		m_mics << qMakePair(c, s.source);
	}
	if (m_mics.isEmpty())
		v->addWidget(clbl(T("Aucun micro dans la console."), "muted"));
	m_state = clbl(QString(), "big");
	m_state->setAlignment(Qt::AlignCenter);
	v->addWidget(m_state);
	m_resultBox = new QVBoxLayout;
	m_resultBox->setSpacing(6);
	v->addLayout(m_resultBox);
	v->addStretch();
	auto *bottom = new QHBoxLayout;
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	m_listen = new QPushButton(T("Écouter 5 s"));
	m_listen->setObjectName("pill");
	m_apply = new QPushButton(T("Appliquer les décalages"));
	m_apply->setObjectName("pillPrimary");
	m_apply->setEnabled(false);
	bottom->addWidget(close);
	bottom->addStretch();
	bottom->addWidget(m_listen);
	bottom->addWidget(m_apply);
	v->addLayout(bottom);
	connect(close, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_listen, &QPushButton::clicked, this, [this] { listen(); });
	connect(m_apply, &QPushButton::clicked, this, [this] {
		m_sync->apply();
		m_state->setText(T("Décalages appliqués ✓"));
		m_apply->setEnabled(false);
	});
	connect(m_sync, &ClapSync::progress, this, [this](int ms) {
		m_state->setText(QString(T("Clap ! … %1 s")).arg((ms + 999) / 1000));
	});
	connect(m_sync, &ClapSync::finished, this, &ClapSyncDialog::showResults);
	connect(this, &QDialog::finished, m_sync, &ClapSync::cancel);
}

void ClapSyncDialog::listen(int shot, int ms)
{
	if (shot >= 0) {
		const int k = m_camera->findData(shot);
		if (k >= 0)
			m_camera->setCurrentIndex(k);
	}
	const int i = m_camera->currentData().toInt();
	if (m_camera->count() == 0 || i < 0 || i >= m_studio->shots().size())
		return;
	QVector<obs_source_t *> mics;
	for (const auto &m : m_mics)
		if (m.first->isChecked())
			mics << m.second;
	while (QLayoutItem *it = m_resultBox->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	m_apply->setEnabled(false);
	m_listen->setEnabled(false);
	m_sync->start(m_studio->shots()[i].input, mics, ms);
}

void ClapSyncDialog::showResults(bool ok)
{
	m_listen->setEnabled(true);
	m_listen->setText(T("Recommencer"));
	m_state->setText(ok ? (m_sync->usedPicture() ? T("Clap vu sur l'image") : T("Clap entendu"))
			    : T("Pas de clap entendu : recommencez plus fort, près des micros."));
	for (const ClapSync::Result &r : m_sync->results()) {
		auto *row = new QFrame;
		row->setObjectName("res");
		auto *h = new QHBoxLayout(row);
		h->setContentsMargins(14, 8, 14, 8);
		h->addWidget(new QLabel(QString::fromUtf8(obs_source_get_name(r.mic))), 1);
		const QString val = r.heard ? QString(T("%1 ms (avant : %2 ms)"))
						      .arg(r.offsetMs > 0 ? "+" + QString::number(r.offsetMs) : QString::number(r.offsetMs))
						      .arg(r.oldMs)
					    : T("pas entendu");
		h->addWidget(new QLabel(val));
		m_resultBox->addWidget(row);
	}
	if (m_sync->usedPicture())
		m_resultBox->addWidget(clbl(T("La caméra n'a pas de son : le clap est lu sur l'image, à une image près."), "muted"));
	m_apply->setEnabled(ok);
}
