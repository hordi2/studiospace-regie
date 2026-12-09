#include "camerascolordialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "sourcetunedialog.h"
#include "theme.h"
#include "core/gradefilter.h"
#include "core/livegrade.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>
#include <cmath>

namespace {
QLabel *lbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}
} // namespace

CamerasColorDialog::CamerasColorDialog(Engine *engine, const QVector<obs_source_t *> &cameras, QWidget *parent)
	: QDialog(parent), m_engine(engine)
{
	for (obs_source_t *c : cameras)
		if (c && !m_cams.contains(c))
			m_cams.push_back(obs_source_get_ref(c));
	m_amb = livegrade::currentAmbiance(m_cams);
	setWindowTitle(T("Couleur de toutes les caméras"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#h2 { font-family: "Sora"; font-size: 15px; font-weight: 600; color: #7EA6FF; margin-top: 6px; }
QLabel#cam { font-family: "Sora"; font-weight: 600; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#tile { background: #0D1846; border-radius: 14px; }
QComboBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#pill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 6px 14px; }
QPushButton#pill:hover { border-color: #7EA6FF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 10px; font-weight: 700; }
QScrollArea { background: transparent; border: none; }
)");
	resize(1320, 800);
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(18);

	// Left: every camera, live, as it goes on air.
	auto *left = new QVBoxLayout;
	left->addWidget(lbl(T("Couleur de toutes les caméras"), "h1"));
	auto *grid = new QGridLayout;
	grid->setSpacing(12);
	const int cols = m_cams.size() <= 4 ? 2 : 3;
	for (int i = 0; i < m_cams.size(); ++i) {
		obs_source_t *c = m_cams[i];
		auto *tile = new QFrame;
		tile->setObjectName("tile");
		auto *tl = new QVBoxLayout(tile);
		tl->setContentsMargins(8, 8, 8, 8);
		auto *disp = new SourceDisplay;
		disp->setSource(c);
		disp->setFixedHeight(m_cams.size() <= 2 ? 250 : 170);
		tl->addWidget(disp, 1);
		auto *still = new QLabel;
		still->setAlignment(Qt::AlignCenter);
		still->setVisible(false);
		still->setFixedHeight(m_cams.size() <= 2 ? 250 : 170);
		tl->addWidget(still, 1);
		m_displays.push_back(disp);
		m_stills.push_back(still);
		auto *row = new QHBoxLayout;
		auto *use = new QCheckBox(QString::fromUtf8(obs_source_get_name(c)));
		use->setChecked(true);
		use->setObjectName("cam");
		m_use.push_back(use);
		auto *tune = new QPushButton(T("Régler cette caméra…"));
		tune->setObjectName("pill");
		tune->setCursor(Qt::PointingHandCursor);
		row->addWidget(use, 1);
		row->addWidget(tune);
		tl->addLayout(row);
		connect(tune, &QPushButton::clicked, this, [this, c] {
			SourceTuneDialog dlg(c, this);
			dlg.exec();
		});
		grid->addWidget(tile, i / cols, i % cols);
	}
	left->addLayout(grid);
	left->addStretch(1);
	auto *hint = lbl(T("Chaque caméra garde son réglage, et l'ambiance commune passe par-dessus toutes. Tout s'applique tout de suite, à l'antenne aussi, et reste enregistré."), "muted");
	left->addWidget(hint);
	root->addLayout(left, 3);

	// Right: ambiance, match, copy.
	auto *card = new QFrame;
	card->setObjectName("card");
	card->setMinimumWidth(440);
	auto *cardL = new QVBoxLayout(card);
	auto *area = new QScrollArea;
	area->setWidgetResizable(true);
	auto *inner = new QWidget;
	inner->setObjectName("inner");
	inner->setStyleSheet("QWidget#inner { background: transparent; }");
	auto *v = new QVBoxLayout(inner);
	v->setSpacing(8);
	area->setWidget(inner);
	cardL->addWidget(area);
	root->addWidget(card, 2);

	v->addWidget(lbl(T("Ambiance commune (toutes les caméras)"), "h2"));
	m_ambList = new QComboBox;
	v->addWidget(m_ambList);
	refreshAmbianceList();
	connect(m_ambList, &QComboBox::currentIndexChanged, this, [this] {
		if (m_sync)
			return;
		const QString key = m_ambList->currentData().toString();
		if (!key.isEmpty())
			chooseAmbiance(key);
	});
	auto *g = new QGridLayout;
	g->setVerticalSpacing(4);
	struct S {
		QString label;
		const char *key;
		int min, max;
		double scale;
	} sliders[] = {{T("Exposition"), "exposure", -100, 100, 100},
		       {T("Contraste"), "contrast", -100, 100, 100},
		       {T("Ombres"), "shadows", -100, 100, 100},
		       {T("Hautes lumières"), "highlights", -100, 100, 100},
		       {T("Température (froid ↔ chaud)"), "temperature", -100, 100, 100},
		       {T("Teinte (vert ↔ magenta)"), "tint", -100, 100, 100},
		       {T("Saturation"), "saturation", -100, 100, 100},
		       {T("Vibrance"), "vibrance", -100, 100, 100},
		       {T("Vignettage"), "vignette", 0, 100, 100}};
	int row = 0;
	for (const S &s : sliders) {
		g->addWidget(lbl(s.label, "muted"), row, 0);
		auto *sl = new QSlider(Qt::Horizontal);
		sl->setRange(s.min, s.max);
		g->addWidget(sl, row, 1);
		m_binds.push_back({sl, s.key, s.scale});
		connect(sl, &QSlider::valueChanged, this, [this, key = s.key, scale = s.scale](int x) {
			if (m_sync)
				return;
			obs_data_set_double(m_amb, key, x / scale);
			pushAmbiance();
		});
		++row;
	}
	v->addLayout(g);
	auto *ar = new QHBoxLayout;
	auto *save = new QPushButton(T("Enregistrer cette ambiance…"));
	auto *del = new QPushButton(T("Supprimer"));
	auto *zero = new QPushButton(T("Remettre à zéro"));
	for (QPushButton *b : {save, del, zero}) {
		b->setObjectName("pill");
		b->setCursor(Qt::PointingHandCursor);
		ar->addWidget(b);
	}
	v->addLayout(ar);
	connect(save, &QPushButton::clicked, this, [this] {
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Ambiance"), T("Nom (ex. Culte du dimanche, Concert jeunes)"),
							   QLineEdit::Normal, QString(), &ok).trimmed();
		if (!ok || name.isEmpty())
			return;
		livegrade::saveAmbiance(name, m_amb);
		refreshAmbianceList("perso:" + name);
	});
	connect(del, &QPushButton::clicked, this, [this] {
		livegrade::removeAmbiance(m_ambList->currentData().toString());
		refreshAmbianceList();
	});
	connect(zero, &QPushButton::clicked, this, [this] { chooseAmbiance("neutre"); });

	v->addWidget(lbl(T("Accorder les caméras entre elles"), "h2"));
	v->addWidget(lbl(T("Les caméras cochées prennent la lumière et les couleurs de la caméra principale. Leur propre réglage de couleur repart de zéro."), "muted"));
	auto *mr = new QHBoxLayout;
	mr->addWidget(lbl(T("Caméra principale"), "muted"));
	m_main = new QComboBox;
	for (obs_source_t *c : std::as_const(m_cams))
		m_main->addItem(QString::fromUtf8(obs_source_get_name(c)));
	mr->addWidget(m_main, 1);
	v->addLayout(mr);
	auto *match = new QPushButton(T("Égaliser avec la caméra principale"));
	match->setObjectName("primary");
	match->setCursor(Qt::PointingHandCursor);
	v->addWidget(match);
	m_report = lbl(QString(), "muted");
	v->addWidget(m_report);
	connect(match, &QPushButton::clicked, this, &CamerasColorDialog::matchAll);

	v->addWidget(lbl(T("Copier un réglage"), "h2"));
	auto *cr = new QHBoxLayout;
	cr->addWidget(lbl(T("Réglage de"), "muted"));
	m_copyFrom = new QComboBox;
	for (obs_source_t *c : std::as_const(m_cams))
		m_copyFrom->addItem(QString::fromUtf8(obs_source_get_name(c)));
	cr->addWidget(m_copyFrom, 1);
	v->addLayout(cr);
	auto *copy = new QPushButton(T("Copier vers les caméras cochées"));
	copy->setObjectName("pill");
	copy->setCursor(Qt::PointingHandCursor);
	v->addWidget(copy);
	connect(copy, &QPushButton::clicked, this, [this] {
		const int i = m_copyFrom->currentIndex();
		if (i < 0 || i >= m_cams.size())
			return;
		livegrade::copyCorrection(m_cams[i], checkedCameras());
		m_report->setText(T("Réglage de %1 copié.").arg(m_copyFrom->currentText()));
	});
	v->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("primary");
	cardL->addWidget(close);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	refreshSliders();
}

CamerasColorDialog::~CamerasColorDialog()
{
	obs_data_release(m_amb);
	for (obs_source_t *c : std::as_const(m_cams))
		obs_source_release(c);
}

QVector<obs_source_t *> CamerasColorDialog::checkedCameras() const
{
	QVector<obs_source_t *> v;
	for (int i = 0; i < m_cams.size(); ++i)
		if (m_use[i]->isChecked())
			v.push_back(m_cams[i]);
	return v;
}

void CamerasColorDialog::pushAmbiance() { livegrade::applyAmbiance(checkedCameras(), m_amb); }

void CamerasColorDialog::refreshSliders()
{
	m_sync = true;
	for (const Bind &b : std::as_const(m_binds))
		b.s->setValue(int(std::lround(obs_data_get_double(m_amb, b.key) * b.scale)));
	m_sync = false;
}

void CamerasColorDialog::refreshAmbianceList(const QString &select)
{
	m_sync = true;
	m_ambList->clear();
	m_ambList->addItem(T("Choisir une ambiance…"), QString());
	for (const livegrade::Ambiance &a : livegrade::ambiances())
		m_ambList->addItem(a.builtIn ? a.label : T("★ %1").arg(a.label), a.key);
	m_ambList->setCurrentIndex(std::max(0, m_ambList->findData(select)));
	m_sync = false;
}

void CamerasColorDialog::chooseAmbiance(const QString &key)
{
	if (!livegrade::loadAmbiance(key, m_amb))
		return;
	m_sync = true;
	m_ambList->setCurrentIndex(std::max(0, m_ambList->findData(key)));
	m_sync = false;
	refreshSliders();
	pushAmbiance();
}

void CamerasColorDialog::matchAll()
{
	const int mi = m_main->currentIndex();
	if (mi < 0 || mi >= m_cams.size())
		return;
	QStringList lines;
	for (obs_source_t *c : checkedCameras()) {
		if (c == m_cams[mi])
			continue;
		double before = 0, after = 0;
		if (livegrade::matchCamera(m_engine, m_cams[mi], c, &before, &after))
			lines << T("%1 : écart de couleur %2 % → %3 %")
					 .arg(QString::fromUtf8(obs_source_get_name(c)))
					 .arg(int(std::lround(before * 100)))
					 .arg(int(std::lround(after * 100)));
		else
			lines << T("%1 : pas d'image pour l'instant.").arg(QString::fromUtf8(obs_source_get_name(c)));
	}
	m_report->setText(lines.isEmpty() ? T("Coche au moins une autre caméra.") : lines.join("\n"));
}

QString CamerasColorDialog::matchReport() const { return m_report->text(); }

void CamerasColorDialog::usePictures()
{
	for (int i = 0; i < m_cams.size(); ++i) {
		const QImage img = livegrade::picture(m_engine, m_cams[i], 2000)
					   .scaled(m_displays[i]->width(), m_displays[i]->height(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
		m_displays[i]->setVisible(false);
		m_stills[i]->setPixmap(QPixmap::fromImage(img));
		m_stills[i]->setVisible(true);
	}
}
