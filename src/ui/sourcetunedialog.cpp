#include "sourcetunedialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {
struct Role {
	const char *key;
	const char *id;
	const char *name;
};
// The filter name is the key that finds it again after a restart.
const Role kRoles[] = {
	{"crop", "crop_filter", "StudioSpace · Recadrage"},
	{"color", "color_filter_v2", "StudioSpace · Couleurs"},
	{"lut", "clut_filter", "StudioSpace · LUT"},
	{"key", "chroma_key_filter_v2", "StudioSpace · Fond vert"},
};

const Role *roleOf(const char *key)
{
	for (const Role &r : kRoles)
		if (strcmp(r.key, key) == 0)
			return &r;
	return nullptr;
}

QLabel *tlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

// Slider with its value shown on the right.
QSlider *slider(QGridLayout *g, int row, const QString &label, int min, int max, int value)
{
	g->addWidget(tlbl(label, "muted"), row, 0);
	auto *s = new QSlider(Qt::Horizontal);
	s->setRange(min, max);
	s->setValue(value);
	g->addWidget(s, row, 1);
	auto *v = tlbl(QString::number(value), "muted");
	v->setMinimumWidth(40);
	g->addWidget(v, row, 2);
	QObject::connect(s, &QSlider::valueChanged, v, [v](int x) { v->setText(QString::number(x)); });
	return s;
}
} // namespace

obs_source_t *SourceTuneDialog::filter(obs_source_t *src, const char *role, bool create)
{
	const Role *r = roleOf(role);
	if (!src || !r)
		return nullptr;
	obs_source_t *f = obs_source_get_filter_by_name(src, r->name);
	if (f || !create)
		return f; // caller releases
	f = obs_source_create_private(r->id, r->name, nullptr);
	if (!f)
		return nullptr;
	obs_source_filter_add(src, f);
	return f;
}

void SourceTuneDialog::removeFilter(obs_source_t *src, const char *role)
{
	if (obs_source_t *f = filter(src, role, false)) {
		obs_source_filter_remove(src, f);
		obs_source_release(f);
	}
}

void SourceTuneDialog::setGreenScreen(obs_source_t *src, bool on, const QString &color, int similarity,
				      int smoothness, int spill)
{
	if (!on) {
		removeFilter(src, "key");
		return;
	}
	obs_source_t *f = filter(src, "key", true);
	if (!f)
		return;
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "key_color_type", color.toUtf8().constData());
	obs_data_set_int(d, "similarity", similarity);
	obs_data_set_int(d, "smoothness", smoothness);
	obs_data_set_int(d, "spill", spill);
	obs_source_update(f, d);
	obs_data_release(d);
	obs_source_release(f);
}

SourceTuneDialog::SourceTuneDialog(obs_source_t *source, QWidget *parent)
	: QDialog(parent), m_source(obs_source_get_ref(source))
{
	setWindowTitle(T("Fond vert et image"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#h2 { font-family: "Sora"; font-size: 15px; font-weight: 600; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#screen { background: #000; border-radius: 14px; }
QComboBox, QSpinBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#pill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 6px 14px; }
QPushButton#pill:hover { border-color: #7EA6FF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 12px; font-weight: 700; }
)");
	resize(1100, 680);
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(18);

	// Left: the picture, live.
	auto *left = new QVBoxLayout;
	left->addWidget(tlbl(QString(T("Fond vert et image · <b>%1</b>"))
				     .arg(QString::fromUtf8(obs_source_get_name(source)).toHtmlEscaped()),
			     "h1"));
	auto *screen = new QFrame;
	screen->setObjectName("screen");
	auto *sl = new QVBoxLayout(screen);
	sl->setContentsMargins(4, 4, 4, 4);
	auto *display = new SourceDisplay;
	display->setSource(source);
	sl->addWidget(display);
	left->addWidget(screen, 1);
	auto *hint = tlbl(T("Les réglages s'appliquent tout de suite, à l'antenne aussi, et restent enregistrés avec la source."),
			  "muted");
	hint->setWordWrap(true);
	left->addWidget(hint);
	root->addLayout(left, 3);

	// Right: the settings.
	auto *card = new QFrame;
	card->setObjectName("card");
	card->setMinimumWidth(380);
	auto *v = new QVBoxLayout(card);
	v->setContentsMargins(18, 16, 18, 16);
	v->setSpacing(10);
	root->addWidget(card, 2);

	// Green screen ------------------------------------------------------
	v->addWidget(tlbl(T("Fond vert"), "h2"));
	obs_source_t *key = filter(source, "key", false);
	obs_data_t *ks = key ? obs_source_get_settings(key) : nullptr;
	auto *keyOn = new QCheckBox(T("Retirer le fond (vert, bleu…)"));
	keyOn->setChecked(key != nullptr);
	v->addWidget(keyOn);
	auto *kg = new QGridLayout;
	kg->addWidget(tlbl(T("Couleur du fond"), "muted"), 0, 0);
	auto *color = new QComboBox;
	color->addItem(T("Vert"), "green");
	color->addItem(T("Bleu"), "blue");
	color->addItem(T("Magenta"), "magenta");
	if (ks)
		color->setCurrentIndex(qMax(0, color->findData(QString::fromUtf8(obs_data_get_string(ks, "key_color_type")))));
	kg->addWidget(color, 0, 1, 1, 2);
	auto *sim = slider(kg, 1, T("Tolérance"), 1, 1000, ks ? int(obs_data_get_int(ks, "similarity")) : 400);
	auto *smooth = slider(kg, 2, T("Douceur des bords"), 1, 1000, ks ? int(obs_data_get_int(ks, "smoothness")) : 80);
	auto *spill = slider(kg, 3, T("Reflets verts sur la peau"), 1, 1000, ks ? int(obs_data_get_int(ks, "spill")) : 100);
	v->addLayout(kg);
	if (ks)
		obs_data_release(ks);
	if (key)
		obs_source_release(key);
	auto applyKey = [this, keyOn, color, sim, smooth, spill] {
		setGreenScreen(m_source, keyOn->isChecked(), color->currentData().toString(), sim->value(), smooth->value(),
			       spill->value());
		for (QWidget *w : {static_cast<QWidget *>(color), static_cast<QWidget *>(sim), static_cast<QWidget *>(smooth),
				   static_cast<QWidget *>(spill)})
			w->setEnabled(keyOn->isChecked());
	};
	connect(keyOn, &QCheckBox::toggled, this, applyKey);
	connect(color, &QComboBox::currentIndexChanged, this, applyKey);
	for (QSlider *s : {sim, smooth, spill})
		connect(s, &QSlider::valueChanged, this, applyKey);
	for (QWidget *w : {static_cast<QWidget *>(color), static_cast<QWidget *>(sim), static_cast<QWidget *>(smooth),
			   static_cast<QWidget *>(spill)})
		w->setEnabled(keyOn->isChecked());

	// Colours -------------------------------------------------------------
	v->addSpacing(6);
	v->addWidget(tlbl(T("Couleurs"), "h2"));
	obs_source_t *col = filter(source, "color", false);
	obs_data_t *cs = col ? obs_source_get_settings(col) : nullptr;
	auto *cg = new QGridLayout;
	auto *bright = slider(cg, 0, T("Luminosité"), -100, 100, cs ? int(obs_data_get_double(cs, "brightness") * 100) : 0);
	auto *contrast = slider(cg, 1, T("Contraste"), -100, 100, cs ? int(obs_data_get_double(cs, "contrast") * 50) : 0);
	auto *sat = slider(cg, 2, T("Saturation"), -100, 100, cs ? int(obs_data_get_double(cs, "saturation") * 100) : 0);
	v->addLayout(cg);
	if (cs)
		obs_data_release(cs);
	if (col)
		obs_source_release(col);
	auto applyColor = [this, bright, contrast, sat] {
		if (!bright->value() && !contrast->value() && !sat->value()) {
			removeFilter(m_source, "color");
			return;
		}
		obs_source_t *f = filter(m_source, "color", true);
		if (!f)
			return;
		obs_data_t *d = obs_data_create();
		obs_data_set_double(d, "brightness", bright->value() / 100.0);
		obs_data_set_double(d, "contrast", contrast->value() / 50.0);
		obs_data_set_double(d, "saturation", sat->value() / 100.0);
		obs_source_update(f, d);
		obs_data_release(d);
		obs_source_release(f);
	};
	for (QSlider *s : {bright, contrast, sat})
		connect(s, &QSlider::valueChanged, this, applyColor);

	// LUT -------------------------------------------------------------------
	auto *lutRow = new QHBoxLayout;
	obs_source_t *lut = filter(source, "lut", false);
	QString lutPath;
	if (lut) {
		obs_data_t *d = obs_source_get_settings(lut);
		lutPath = QString::fromUtf8(obs_data_get_string(d, "image_path"));
		obs_data_release(d);
		obs_source_release(lut);
	}
	auto *lutLabel = tlbl(lutPath.isEmpty() ? T("Aucun « look » (LUT)") : QFileInfo(lutPath).fileName(), "muted");
	lutRow->addWidget(lutLabel, 1);
	auto *lutPick = new QPushButton(T("Choisir un LUT…"));
	lutPick->setObjectName("pill");
	auto *lutOff = new QPushButton(T("Retirer"));
	lutOff->setObjectName("pill");
	lutRow->addWidget(lutPick);
	lutRow->addWidget(lutOff);
	v->addLayout(lutRow);
	connect(lutPick, &QPushButton::clicked, this, [this, lutLabel] {
		const QString f = QFileDialog::getOpenFileName(this, T("Fichier LUT"), {},
							       T("LUT (*.cube *.png *.CUBE *.PNG)"));
		if (f.isEmpty())
			return;
		obs_source_t *flt = filter(m_source, "lut", true);
		if (!flt)
			return;
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "image_path", f.toUtf8().constData());
		obs_data_set_double(d, "clut_amount", 1.0);
		obs_source_update(flt, d);
		obs_data_release(d);
		obs_source_release(flt);
		lutLabel->setText(QFileInfo(f).fileName());
	});
	connect(lutOff, &QPushButton::clicked, this, [this, lutLabel] {
		removeFilter(m_source, "lut");
		lutLabel->setText(T("Aucun « look » (LUT)"));
	});

	// Crop ----------------------------------------------------------------
	v->addSpacing(6);
	v->addWidget(tlbl(T("Recadrage (pixels retirés)"), "h2"));
	obs_source_t *crop = filter(source, "crop", false);
	obs_data_t *crs = crop ? obs_source_get_settings(crop) : nullptr;
	auto *crg = new QGridLayout;
	const char *sides[] = {"left", "top", "right", "bottom"};
	const QString labels[] = {T("Gauche"), T("Haut"), T("Droite"), T("Bas")};
	QVector<QSpinBox *> spins;
	for (int i = 0; i < 4; ++i) {
		crg->addWidget(tlbl(labels[i], "muted"), i / 2, (i % 2) * 2);
		auto *sp = new QSpinBox;
		sp->setRange(0, 4000);
		sp->setSingleStep(10);
		sp->setValue(crs ? int(obs_data_get_int(crs, sides[i])) : 0);
		crg->addWidget(sp, i / 2, (i % 2) * 2 + 1);
		spins << sp;
	}
	v->addLayout(crg);
	if (crs)
		obs_data_release(crs);
	if (crop)
		obs_source_release(crop);
	auto applyCrop = [this, spins] {
		bool any = false;
		for (QSpinBox *s : spins)
			any |= s->value() != 0;
		if (!any) {
			removeFilter(m_source, "crop");
			return;
		}
		obs_source_t *f = filter(m_source, "crop", true);
		if (!f)
			return;
		obs_data_t *d = obs_data_create();
		const char *keys[] = {"left", "top", "right", "bottom"};
		for (int i = 0; i < 4; ++i)
			obs_data_set_int(d, keys[i], spins[i]->value());
		obs_data_set_bool(d, "relative", true);
		obs_source_update(f, d);
		obs_data_release(d);
		obs_source_release(f);
	};
	for (QSpinBox *s : spins)
		connect(s, &QSpinBox::valueChanged, this, applyCrop);

	v->addStretch();
	auto *close = new QPushButton(T("Terminé"));
	close->setObjectName("primary");
	close->setCursor(Qt::PointingHandCursor);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	v->addWidget(close);
}

SourceTuneDialog::~SourceTuneDialog()
{
	obs_source_release(m_source);
}
