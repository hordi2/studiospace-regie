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
#include <QSignalBlocker>
#include <cmath>
#include <memory>
#include <QScrollArea>
#include <QTabWidget>
#include "core/gradefilter.h"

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
	{"grade", "studiospace_grade", "StudioSpace · Étalonnage"},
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
	// The common ambiance of all cameras stays last.
	if (obs_source_t *amb = obs_source_get_filter_by_name(src, "StudioSpace · Ambiance commune")) {
		obs_source_filter_set_order(src, amb, OBS_ORDER_MOVE_BOTTOM);
		obs_source_release(amb);
	}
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
	setWindowTitle(T("Image : couleur, lumière, masque"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#h2 { font-family: "Sora"; font-size: 15px; font-weight: 600; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#screen { background: #000; border-radius: 14px; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: transparent; color: #9FB4E6; padding: 8px 12px; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: white; border-bottom: 2px solid #1A5BFF; }
QComboBox, QSpinBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#pill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 6px 14px; }
QPushButton#pill:hover { border-color: #7EA6FF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 12px; font-weight: 700; }
QScrollArea { background: transparent; border: none; }
)");
	resize(1240, 760);
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(18);

	// Left: the picture, live.
	auto *left = new QVBoxLayout;
	left->addWidget(tlbl(QString(T("Image · <b>%1</b>")).arg(QString::fromUtf8(obs_source_get_name(source)).toHtmlEscaped()),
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

	auto *card = new QFrame;
	card->setObjectName("card");
	card->setMinimumWidth(430);
	auto *cv = new QVBoxLayout(card);
	cv->setContentsMargins(14, 12, 14, 14);
	auto *tabs = new QTabWidget;
	cv->addWidget(tabs, 1);
	root->addWidget(card, 2);
	auto page = [tabs](const QString &title) {
		auto *area = new QScrollArea;
		area->setWidgetResizable(true);
		auto *w = new QWidget;
		w->setStyleSheet("background: transparent;");
		auto *v = new QVBoxLayout(w);
		v->setContentsMargins(4, 10, 4, 4);
		v->setSpacing(8);
		area->setWidget(w);
		tabs->addTab(area, title);
		return v;
	};

	// ---- Grading filter (light, colour, wheels, mask, vignette) ----------
	obs_source_t *g = filter(source, "grade", true);
	m_gradeSettings = g ? obs_source_get_settings(g) : obs_data_create();
	if (g)
		obs_source_release(g);
	struct Bind {
		QSlider *s;
		const char *key;
		double scale;
	};
	auto binds = std::make_shared<QVector<Bind>>();
	auto pushGrade = [this] {
		if (obs_source_t *f = filter(m_source, "grade", true)) {
			obs_source_update(f, m_gradeSettings);
			obs_source_release(f);
		}
	};
	// Slider bound to a setting: value = slider / scale.
	auto bindSlider = [this, binds, pushGrade](QGridLayout *gl, int row, const QString &label, const char *key, int min,
						     int max, double scale) {
		QSlider *s = slider(gl, row, label, min, max, int(std::lround(obs_data_get_double(m_gradeSettings, key) * scale)));
		binds->push_back({s, key, scale});
		connect(s, &QSlider::valueChanged, this, [this, key, scale, pushGrade](int v) {
			obs_data_set_double(m_gradeSettings, key, v / scale);
			pushGrade();
		});
		return s;
	};
	auto refreshSliders = [this, binds] {
		for (const Bind &b : *binds) {
			b.s->setValue(int(std::lround(obs_data_get_double(m_gradeSettings, b.key) * b.scale)));
		}
	};

	// Tab 1: light and colour.
	{
		QVBoxLayout *v = page(T("Lumière et couleur"));
		auto *lookRow = new QHBoxLayout;
		lookRow->addWidget(tlbl(T("Look prêt à l'emploi"), "muted"));
		auto *look = new QComboBox;
		look->addItem(T("Choisir…"), QString());
		for (const grade::Look &l : grade::looks())
			look->addItem(l.label, l.key);
		lookRow->addWidget(look, 1);
		v->addLayout(lookRow);
		connect(look, &QComboBox::activated, this, [this, look, pushGrade, refreshSliders](int i) {
			const QString key = look->itemData(i).toString();
			if (key.isEmpty())
				return;
			grade::applyLook(m_gradeSettings, key);
			pushGrade();
			refreshSliders();
		});
		v->addWidget(tlbl(T("Lumière"), "h2"));
		auto *gl = new QGridLayout;
		bindSlider(gl, 0, T("Exposition"), "exposure", -200, 200, 100);
		bindSlider(gl, 1, T("Contraste"), "contrast", -100, 100, 100);
		bindSlider(gl, 2, T("Hautes lumières"), "highlights", -100, 100, 100);
		bindSlider(gl, 3, T("Ombres"), "shadows", -100, 100, 100);
		bindSlider(gl, 4, T("Blancs"), "whites", -100, 100, 100);
		bindSlider(gl, 5, T("Noirs"), "blacks", -100, 100, 100);
		v->addLayout(gl);
		v->addWidget(tlbl(T("Couleur"), "h2"));
		auto *cl = new QGridLayout;
		bindSlider(cl, 0, T("Température (froid ↔ chaud)"), "temperature", -100, 100, 100);
		bindSlider(cl, 1, T("Teinte (vert ↔ magenta)"), "tint", -100, 100, 100);
		bindSlider(cl, 2, T("Saturation"), "saturation", -100, 100, 100);
		bindSlider(cl, 3, T("Vibrance"), "vibrance", -100, 100, 100);
		bindSlider(cl, 4, T("Rotation des teintes"), "hue", -180, 180, 1);
		v->addLayout(cl);
		auto *reset = new QPushButton(T("Tout remettre à zéro"));
		reset->setObjectName("pill");
		connect(reset, &QPushButton::clicked, this, [this, pushGrade, refreshSliders] {
			grade::resetColor(m_gradeSettings);
			pushGrade();
			refreshSliders();
		});
		v->addWidget(reset, 0, Qt::AlignLeft);
		v->addStretch();
	}

	// Tab 2: colour wheels.
	{
		QVBoxLayout *v = page(T("Roues"));
		auto *help = tlbl(T("Comme dans DaVinci : teinter les ombres, les tons moyens et les hautes lumières "
				    "séparément. Teinte = la couleur, Force = combien, Niveau = plus clair ou plus sombre."),
				  "muted");
		help->setWordWrap(true);
		v->addWidget(help);
		const struct {
			const char *prefix;
			QString title;
		} wheels[] = {{"lift", T("Ombres (lift)")}, {"gamma", T("Tons moyens (gamma)")}, {"gain", T("Hautes lumières (gain)")}};
		for (const auto &w : wheels) {
			v->addWidget(tlbl(w.title, "h2"));
			auto *gl = new QGridLayout;
			const QByteArray p(w.prefix);
			// Keys must outlive the lambdas: static strings per wheel.
			static QList<QByteArray> keep;
			keep << p + "_hue" << p + "_amount" << p + "_level";
			bindSlider(gl, 0, T("Teinte (0-360°)"), keep[keep.size() - 3].constData(), 0, 360, 1);
			bindSlider(gl, 1, T("Force"), keep[keep.size() - 2].constData(), 0, 100, 100);
			bindSlider(gl, 2, T("Niveau"), keep[keep.size() - 1].constData(), -100, 100, 100);
			v->addLayout(gl);
		}
		v->addStretch();
	}

	// Tab 3: mask and vignette.
	{
		QVBoxLayout *v = page(T("Masque"));
		auto *help = tlbl(T("Garder une forme de l'image (le reste devient transparent) : un invité dans un cercle, "
				    "une fenêtre arrondie, un cadre. Inverser pour percer un trou."),
				  "muted");
		help->setWordWrap(true);
		v->addWidget(help);
		auto *row = new QHBoxLayout;
		row->addWidget(tlbl(T("Forme"), "muted"));
		auto *shape = new QComboBox;
		shape->addItem(T("Aucun masque"), 0);
		shape->addItem(T("Rectangle (coins arrondis)"), 1);
		shape->addItem(T("Ellipse ou cercle"), 2);
		shape->setCurrentIndex(qMax(0, shape->findData(int(obs_data_get_int(m_gradeSettings, "mask_shape")))));
		row->addWidget(shape, 1);
		v->addLayout(row);
		connect(shape, &QComboBox::currentIndexChanged, this, [this, shape, pushGrade] {
			obs_data_set_int(m_gradeSettings, "mask_shape", shape->currentData().toInt());
			pushGrade();
		});
		auto *gl = new QGridLayout;
		bindSlider(gl, 0, T("Position horizontale"), "mask_x", 0, 100, 100);
		bindSlider(gl, 1, T("Position verticale"), "mask_y", 0, 100, 100);
		bindSlider(gl, 2, T("Largeur"), "mask_w", 5, 100, 100);
		bindSlider(gl, 3, T("Hauteur"), "mask_h", 5, 100, 100);
		bindSlider(gl, 4, T("Coins arrondis"), "mask_round", 0, 100, 100);
		bindSlider(gl, 5, T("Bord doux"), "mask_feather", 0, 30, 100);
		v->addLayout(gl);
		auto *inv = new QCheckBox(T("Inverser (garder l'extérieur)"));
		inv->setChecked(obs_data_get_bool(m_gradeSettings, "mask_invert"));
		connect(inv, &QCheckBox::toggled, this, [this, pushGrade](bool on) {
			obs_data_set_bool(m_gradeSettings, "mask_invert", on);
			pushGrade();
		});
		v->addWidget(inv);
		v->addWidget(tlbl(T("Vignettage"), "h2"));
		auto *vl = new QGridLayout;
		bindSlider(vl, 0, T("Force"), "vignette", 0, 100, 100);
		bindSlider(vl, 1, T("Taille du centre"), "vignette_size", 10, 100, 100);
		v->addLayout(vl);
		v->addStretch();
	}

	// Tab 4: LUT.
	{
		QVBoxLayout *v = page(T("LUT"));
		auto *help = tlbl(T("Un LUT est un « look » tout fait (fichier .cube), comme ceux des caméras ou de DaVinci."), "muted");
		help->setWordWrap(true);
		v->addWidget(help);
		obs_source_t *lut = filter(source, "lut", false);
		QString lutPath;
		double amount = 1.0;
		if (lut) {
			obs_data_t *d = obs_source_get_settings(lut);
			lutPath = QString::fromUtf8(obs_data_get_string(d, "image_path"));
			amount = obs_data_get_double(d, "clut_amount");
			obs_data_release(d);
			obs_source_release(lut);
		}
		auto *lutLabel = tlbl(lutPath.isEmpty() ? T("Aucun « look » (LUT)") : QFileInfo(lutPath).fileName(), "muted");
		v->addWidget(lutLabel);
		auto *row = new QHBoxLayout;
		auto *pick = new QPushButton(T("Choisir un LUT…"));
		pick->setObjectName("pill");
		auto *off = new QPushButton(T("Retirer"));
		off->setObjectName("pill");
		row->addWidget(pick);
		row->addWidget(off);
		row->addStretch();
		v->addLayout(row);
		auto *gl = new QGridLayout;
		QSlider *amt = slider(gl, 0, T("Intensité"), 0, 100, int(amount * 100));
		v->addLayout(gl);
		auto applyLut = [this](const QString &path, double a) {
			obs_source_t *flt = filter(m_source, "lut", true);
			if (!flt)
				return;
			obs_data_t *d = obs_data_create();
			if (!path.isEmpty())
				obs_data_set_string(d, "image_path", path.toUtf8().constData());
			obs_data_set_double(d, "clut_amount", a);
			obs_source_update(flt, d);
			obs_data_release(d);
			obs_source_release(flt);
		};
		connect(pick, &QPushButton::clicked, this, [this, lutLabel, amt, applyLut] {
			const QString f = QFileDialog::getOpenFileName(this, T("Fichier LUT"), {}, T("LUT (*.cube *.png *.CUBE *.PNG)"));
			if (f.isEmpty())
				return;
			applyLut(f, amt->value() / 100.0);
			lutLabel->setText(QFileInfo(f).fileName());
		});
		connect(amt, &QSlider::valueChanged, this, [this, applyLut](int x) {
			if (obs_source_t *f = filter(m_source, "lut", false)) {
				obs_source_release(f);
				applyLut({}, x / 100.0);
			}
		});
		connect(off, &QPushButton::clicked, this, [this, lutLabel] {
			removeFilter(m_source, "lut");
			lutLabel->setText(T("Aucun « look » (LUT)"));
		});
		v->addStretch();
	}

	// Tab 5: green screen.
	{
		QVBoxLayout *v = page(T("Fond vert"));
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
		const QList<QWidget *> parts{color, sim, smooth, spill};
		auto applyKey = [this, keyOn, color, sim, smooth, spill, parts] {
			setGreenScreen(m_source, keyOn->isChecked(), color->currentData().toString(), sim->value(), smooth->value(),
				       spill->value());
			for (QWidget *w : parts)
				w->setEnabled(keyOn->isChecked());
		};
		connect(keyOn, &QCheckBox::toggled, this, applyKey);
		connect(color, &QComboBox::currentIndexChanged, this, applyKey);
		for (QSlider *s : {sim, smooth, spill})
			connect(s, &QSlider::valueChanged, this, applyKey);
		for (QWidget *w : parts)
			w->setEnabled(keyOn->isChecked());
		v->addStretch();
	}

	// Tab 6: crop.
	{
		QVBoxLayout *v = page(T("Recadrage"));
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
	}

	auto *close = new QPushButton(T("Terminé"));
	close->setObjectName("primary");
	close->setCursor(Qt::PointingHandCursor);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	cv->addWidget(close);
}

SourceTuneDialog::~SourceTuneDialog()
{
	obs_data_release(m_gradeSettings);
	obs_source_release(m_source);
}
