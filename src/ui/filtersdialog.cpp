#include "filtersdialog.h"
#include "i18n.h"
#include "theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cstring>

static const char *kStyle = R"(
QDialog { background: #070B24; }
QFrame#col { background: #0D1846; border-radius: 18px; }
QLabel#h1 { font-family: "Sora"; font-size: 21px; font-weight: 300; }
QLabel#eyebrow { color: #7EA6FF; font-size: 10px; font-weight: 700; letter-spacing: 2px; }
QLabel#hint { color: #8E9AC8; font-size: 11px; }
QLabel#formLabel { color: #C9D3F5; font-size: 12px; }
QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { border-radius: 10px; padding: 9px 10px; margin: 1px 0; }
QListWidget::item:selected { background: #1A5BFF; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit { background: #070B24; border: 1px solid rgba(126,166,255,0.35); border-radius: 9px; padding: 5px 8px; }
QComboBox QAbstractItemView { background: #0D1846; selection-background-color: #1A5BFF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 13px; padding: 9px 16px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 13px; padding: 7px 12px; }
QPushButton#icon { background: rgba(255,255,255,0.06); border: none; border-radius: 10px; padding: 6px 10px; }
QScrollArea { background: transparent; border: none; }
)";

static QLabel *lbl(const QString &t, const char *obj)
{
	auto *l = new QLabel(t);
	l->setObjectName(obj);
	return l;
}

QString FiltersDialog::filterLabel(const char *id)
{
	struct Name {
		const char *id;
		const char *fr;
	};
	static const Name names[] = {
		{"chroma_key_filter", "Fond vert (incrustation)"},
		{"color_key_filter", "Couleur transparente"},
		{"luma_key_filter", "Noir ou blanc transparent"},
		{"color_filter", "Correction des couleurs"},
		{"color_grade_filter", "LUT (look de cinéma)"},
		{"clut_filter", "LUT (look de cinéma)"},
		{"crop_filter", "Rogner / ajouter des bords"},
		{"mask_filter", "Masque ou mélange d'image"},
		{"scale_filter", "Mise à l'échelle / proportions"},
		{"scroll_filter", "Défilement"},
		{"sharpness_filter", "Netteté"},
		{"gpu_delay", "Retard de l'image"},
		{"async_delay_filter", "Retard vidéo (asynchrone)"},
		{"hdr_tonemap_filter", "HDR vers SDR"},
		{"basic_eq_filter", "Égaliseur 3 bandes"},
		{"noise_suppress_filter", "Réduction du bruit"},
		{"noise_gate_filter", "Porte de bruit"},
		{"gain_filter", "Gain"},
		{"compressor_filter", "Compresseur"},
		{"limiter_filter", "Limiteur"},
		{"expander_filter", "Expandeur"},
		{"upward_compressor_filter", "Compresseur vers le haut"},
		{"invert_polarity_filter", "Inverser la polarité"},
		{"vst_filter", "Plugin VST 2"},
		{"studiospace_grade", "Étalonnage StudioSpace"},
		{"nv_greenscreen_filter", "Fond vert NVIDIA (IA)"},
		{"nv_redaction_filter", "Floutage NVIDIA"},
		{"render_delay_filter", "Retard de l'image"},
	};
	QString base = QString::fromUtf8(id);
	// Versioned ids ("chroma_key_filter_v2").
	const int v = base.lastIndexOf("_v");
	if (v > 0 && base.mid(v + 2).toInt() > 0)
		base = base.left(v);
	for (const Name &n : names)
		if (base == n.id)
			return T(n.fr);
	const char *disp = obs_source_get_display_name(id);
	return disp ? QString::fromUtf8(disp) : base;
}

QVector<obs_source_t *> FiltersDialog::filtersOf(obs_source_t *source)
{
	QVector<obs_source_t *> out;
	obs_source_enum_filters(
		source, [](obs_source_t *, obs_source_t *f, void *p) { static_cast<QVector<obs_source_t *> *>(p)->append(f); },
		&out);
	return out;
}

FiltersDialog::FiltersDialog(obs_source_t *source, QWidget *parent) : QDialog(parent), m_source(obs_source_get_ref(source))
{
	const bool scene = obs_scene_from_source(source) != nullptr;
	const QString name = QString::fromUtf8(obs_source_get_name(source));
	setWindowTitle(QString(T("Filtres · %1")).arg(name));
	setStyleSheet(theme::styleSheet() + kStyle);
	resize(940, 620);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(10);
	root->addWidget(lbl(QString(T("Filtres · <b>%1</b>")).arg(name.toHtmlEscaped()), "h1"));
	auto *hint = lbl(scene ? T("Les filtres d'une scène s'appliquent à toute l'image de la scène (tout ce qu'elle contient). "
				   "Le premier de la liste passe en premier.")
			       : T("Les filtres s'appliquent à cette source partout où elle apparaît, à l'antenne aussi. "
				   "Le premier de la liste passe en premier."),
			 "hint");
	hint->setWordWrap(true);
	root->addWidget(hint);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(12);
	auto *left = new QFrame;
	left->setObjectName("col");
	left->setFixedWidth(330);
	auto *lv = new QVBoxLayout(left);
	lv->setContentsMargins(12, 12, 12, 12);
	lv->addWidget(lbl(T("FILTRES  ·  dans l'ordre"), "eyebrow"));
	m_list = new QListWidget;
	lv->addWidget(m_list, 1);
	auto *btns = new QHBoxLayout;
	auto *add = new QPushButton(T("＋  Ajouter"));
	add->setObjectName("primary");
	auto *up = new QPushButton("▲");
	up->setObjectName("icon");
	up->setToolTip(T("Monter"));
	auto *down = new QPushButton("▼");
	down->setObjectName("icon");
	down->setToolTip(T("Descendre"));
	auto *ren = new QPushButton("✎");
	ren->setObjectName("icon");
	ren->setToolTip(T("Renommer"));
	auto *del = new QPushButton("✕");
	del->setObjectName("icon");
	del->setToolTip(T("Retirer ce filtre"));
	btns->addWidget(add, 1);
	for (QPushButton *b : {up, down, ren, del})
		btns->addWidget(b);
	lv->addLayout(btns);
	auto *copyRow = new QHBoxLayout;
	auto *copy = new QPushButton(T("Copier les filtres"));
	copy->setObjectName("ghost");
	auto *paste = new QPushButton(T("Coller"));
	paste->setObjectName("ghost");
	copyRow->addWidget(copy, 1);
	copyRow->addWidget(paste, 1);
	lv->addLayout(copyRow);
	cols->addWidget(left);

	auto *right = new QFrame;
	right->setObjectName("col");
	auto *rv = new QVBoxLayout(right);
	rv->setContentsMargins(14, 12, 14, 12);
	m_propsTitle = lbl(T("CHOISISSEZ UN FILTRE"), "eyebrow");
	rv->addWidget(m_propsTitle);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	m_props = new QWidget;
	m_propsLayout = new QVBoxLayout(m_props);
	m_propsLayout->setContentsMargins(0, 0, 0, 0);
	scroll->setWidget(m_props);
	rv->addWidget(scroll, 1);
	cols->addWidget(right, 1);
	root->addLayout(cols, 1);

	auto *bottom = new QHBoxLayout;
	bottom->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("ghost");
	bottom->addWidget(close);
	root->addLayout(bottom);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);

	connect(add, &QPushButton::clicked, this, &FiltersDialog::addMenu);
	connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { showProps(current()); });
	connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
		const QString n = it->data(Qt::UserRole).toString();
		if (obs_source_t *f = obs_source_get_filter_by_name(m_source, n.toUtf8().constData())) {
			obs_source_set_enabled(f, it->checkState() == Qt::Checked);
			obs_source_release(f);
		}
	});
	auto move = [this](obs_order_movement m) {
		if (obs_source_t *f = current()) {
			const QString n = QString::fromUtf8(obs_source_get_name(f));
			obs_source_filter_set_order(m_source, f, m);
			refresh();
			for (int i = 0; i < m_list->count(); ++i)
				if (m_list->item(i)->data(Qt::UserRole).toString() == n)
					m_list->setCurrentRow(i);
		}
	};
	connect(up, &QPushButton::clicked, this, [move] { move(OBS_ORDER_MOVE_UP); });
	connect(down, &QPushButton::clicked, this, [move] { move(OBS_ORDER_MOVE_DOWN); });
	connect(ren, &QPushButton::clicked, this, [this] {
		obs_source_t *f = current();
		if (!f)
			return;
		bool ok = false;
		const QString n = QInputDialog::getText(this, T("Renommer le filtre"), T("Nom"), QLineEdit::Normal,
							QString::fromUtf8(obs_source_get_name(f)), &ok)
					  .trimmed();
		if (!ok || n.isEmpty())
			return;
		if (obs_source_t *other = obs_source_get_filter_by_name(m_source, n.toUtf8().constData())) {
			obs_source_release(other);
			QMessageBox::information(this, T("Renommer le filtre"), T("Un autre filtre porte déjà ce nom."));
			return;
		}
		obs_source_set_name(f, n.toUtf8().constData());
		refresh();
	});
	connect(del, &QPushButton::clicked, this, [this] {
		if (obs_source_t *f = current()) {
			obs_source_filter_remove(m_source, f);
			refresh();
		}
	});
	connect(copy, &QPushButton::clicked, this, [this] {
		obs_data_array_t *arr = obs_data_array_create();
		for (obs_source_t *f : filtersOf(m_source)) {
			obs_data_t *d = obs_save_source(f);
			obs_data_array_push_back(arr, d);
			obs_data_release(d);
		}
		obs_data_t *wrap = obs_data_create();
		obs_data_set_array(wrap, "filters", arr);
		qApp->setProperty("studiospace_filters_clipboard", QString::fromUtf8(obs_data_get_json(wrap)));
		obs_data_release(wrap);
		obs_data_array_release(arr);
	});
	connect(paste, &QPushButton::clicked, this, [this] {
		const QString json = qApp->property("studiospace_filters_clipboard").toString();
		if (json.isEmpty())
			return;
		obs_data_t *wrap = obs_data_create_from_json(json.toUtf8().constData());
		obs_data_array_t *arr = obs_data_get_array(wrap, "filters");
		const size_t n = arr ? obs_data_array_count(arr) : 0;
		for (size_t i = 0; i < n; ++i) {
			obs_data_t *d = obs_data_array_item(arr, i);
			if (obs_source_t *f = obs_load_private_source(d)) {
				QString name = QString::fromUtf8(obs_source_get_name(f));
				for (int k = 2;; ++k) {
					obs_source_t *other = obs_source_get_filter_by_name(m_source, name.toUtf8().constData());
					if (!other)
						break;
					obs_source_release(other);
					name = QString("%1 %2").arg(QString::fromUtf8(obs_source_get_name(f))).arg(k);
				}
				obs_source_set_name(f, name.toUtf8().constData());
				obs_source_filter_add(m_source, f);
				obs_source_release(f);
			}
			obs_data_release(d);
		}
		obs_data_array_release(arr);
		obs_data_release(wrap);
		refresh();
	});
	refresh();
	if (m_list->count())
		m_list->setCurrentRow(0);
}

FiltersDialog::~FiltersDialog() { obs_source_release(m_source); }

obs_source_t *FiltersDialog::current() const
{
	QListWidgetItem *it = m_list->currentItem();
	if (!it)
		return nullptr;
	const QString n = it->data(Qt::UserRole).toString();
	for (obs_source_t *f : filtersOf(m_source))
		if (QString::fromUtf8(obs_source_get_name(f)) == n)
			return f;
	return nullptr;
}

void FiltersDialog::refresh()
{
	const QString keep = m_list->currentItem() ? m_list->currentItem()->data(Qt::UserRole).toString() : QString();
	m_list->blockSignals(true);
	m_list->clear();
	for (obs_source_t *f : filtersOf(m_source)) {
		const QString n = QString::fromUtf8(obs_source_get_name(f));
		auto *it = new QListWidgetItem(QString("%1\n%2").arg(n, filterLabel(obs_source_get_id(f))));
		it->setData(Qt::UserRole, n);
		it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
		it->setCheckState(obs_source_enabled(f) ? Qt::Checked : Qt::Unchecked);
		it->setToolTip(T("Cochez / décochez pour allumer ou éteindre le filtre"));
		m_list->addItem(it);
		if (n == keep)
			m_list->setCurrentItem(it);
	}
	if (!m_list->count())
		m_list->addItem(new QListWidgetItem(T("Aucun filtre. « ＋ Ajouter » pour en mettre un.")));
	m_list->blockSignals(false);
	showProps(current());
}

void FiltersDialog::showProps(obs_source_t *filter)
{
	while (QLayoutItem *it = m_propsLayout->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	if (!filter) {
		m_propsTitle->setText(T("CHOISISSEZ UN FILTRE"));
		return;
	}
	m_propsTitle->setText(filterLabel(obs_source_get_id(filter)).toUpper());
	m_propsLayout->addWidget(propertiesForm(filter));
	m_propsLayout->addStretch();
}

void FiltersDialog::addMenu()
{
	const uint32_t flags = obs_source_get_output_flags(m_source);
	const bool video = flags & OBS_SOURCE_VIDEO, audio = flags & OBS_SOURCE_AUDIO;
	QMenu menu(this);
	QMenu *vm = video ? menu.addMenu(T("Image")) : nullptr;
	QMenu *am = audio ? menu.addMenu(T("Son")) : nullptr;
	const char *id = nullptr;
	struct Entry {
		QString label, id;
	};
	QVector<Entry> v, a;
	for (size_t i = 0; obs_enum_filter_types(i, &id); ++i) {
		const uint32_t cap = obs_get_source_output_flags(id);
		if (cap & OBS_SOURCE_DEPRECATED || cap & OBS_SOURCE_CAP_DISABLED)
			continue;
		if (QString(id).startsWith("studiospace_") && strcmp(id, "studiospace_grade") != 0)
			continue;
		if ((cap & OBS_SOURCE_VIDEO) && video)
			v.append({filterLabel(id), id});
		else if ((cap & OBS_SOURCE_AUDIO) && audio)
			a.append({filterLabel(id), id});
	}
	auto fill = [this](QMenu *m, QVector<Entry> list) {
		std::sort(list.begin(), list.end(), [](const Entry &x, const Entry &y) { return x.label.localeAwareCompare(y.label) < 0; });
		for (const Entry &e : list)
			m->addAction(e.label, this, [this, e] {
				QString name = e.label;
				for (int k = 2;; ++k) {
					obs_source_t *other = obs_source_get_filter_by_name(m_source, name.toUtf8().constData());
					if (!other)
						break;
					obs_source_release(other);
					name = QString("%1 %2").arg(e.label).arg(k);
				}
				obs_source_t *f = obs_source_create(e.id.toUtf8().constData(), name.toUtf8().constData(), nullptr, nullptr);
				if (!f)
					return;
				obs_source_filter_add(m_source, f);
				obs_source_release(f);
				refresh();
				m_list->setCurrentRow(m_list->count() - 1);
			});
		if (list.isEmpty())
			m->addAction(T("Aucun filtre disponible"))->setEnabled(false);
	};
	if (vm)
		fill(vm, v);
	if (am)
		fill(am, a);
	menu.exec(QCursor::pos());
}

// Properties form --------------------------------------------------------------

namespace {
struct FormCtx {
	obs_source_t *src;
	obs_properties_t *props;
};
} // namespace

static QColor toQColor(long long v)
{
	return QColor(int(v & 0xff), int((v >> 8) & 0xff), int((v >> 16) & 0xff), int((v >> 24) & 0xff));
}

static long long fromQColor(const QColor &c)
{
	return (long long)(uint32_t(c.alpha()) << 24 | uint32_t(c.blue()) << 16 | uint32_t(c.green()) << 8 | uint32_t(c.red()));
}

QWidget *propertiesForm(obs_source_t *src, QWidget *parent)
{
	auto *w = new QWidget(parent);
	auto *form = new QFormLayout(w);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setVerticalSpacing(8);
	obs_properties_t *props = obs_source_properties(src);
	if (!props) {
		form->addRow(lbl(T("Ce filtre n'a pas de réglage."), "hint"));
		return w;
	}
	obs_data_t *s = obs_source_get_settings(src);
	QPointer<QWidget> guard(w);
	obs_source_t *ref = obs_source_get_ref(src);
	QObject::connect(w, &QObject::destroyed, [ref, props] {
		obs_properties_destroy(props);
		obs_source_release(ref);
	});
	auto apply = [ref](auto fn) {
		obs_data_t *d = obs_data_create();
		fn(d);
		obs_source_update(ref, d);
		obs_data_release(d);
	};
	for (obs_property_t *p = obs_properties_first(props); p; obs_property_next(&p)) {
		if (!obs_property_visible(p))
			continue;
		const char *name = obs_property_name(p);
		const QString key = QString::fromUtf8(name);
		const QString desc = QString::fromUtf8(obs_property_description(p) ? obs_property_description(p) : name);
		QWidget *field = nullptr;
		switch (obs_property_get_type(p)) {
		case OBS_PROPERTY_BOOL: {
			auto *c = new QCheckBox(desc);
			c->setChecked(obs_data_get_bool(s, name));
			QObject::connect(c, &QCheckBox::toggled, [apply, key](bool on) {
				apply([&](obs_data_t *d) { obs_data_set_bool(d, key.toUtf8().constData(), on); });
			});
			form->addRow(QString(), c);
			continue;
		}
		case OBS_PROPERTY_INT: {
			auto *sp = new QSpinBox;
			sp->setRange(obs_property_int_min(p), obs_property_int_max(p));
			sp->setSingleStep(std::max(1, obs_property_int_step(p)));
			sp->setSuffix(QString::fromUtf8(obs_property_int_suffix(p) ? obs_property_int_suffix(p) : ""));
			sp->setValue(int(obs_data_get_int(s, name)));
			QObject::connect(sp, &QSpinBox::valueChanged, [apply, key](int v) {
				apply([&](obs_data_t *d) { obs_data_set_int(d, key.toUtf8().constData(), v); });
			});
			if (obs_property_int_type(p) == OBS_NUMBER_SLIDER) {
				auto *row = new QWidget;
				auto *h = new QHBoxLayout(row);
				h->setContentsMargins(0, 0, 0, 0);
				auto *sl = new QSlider(Qt::Horizontal);
				sl->setRange(sp->minimum(), sp->maximum());
				sl->setValue(sp->value());
				QObject::connect(sl, &QSlider::valueChanged, sp, &QSpinBox::setValue);
				QObject::connect(sp, &QSpinBox::valueChanged, sl, &QSlider::setValue);
				h->addWidget(sl, 1);
				h->addWidget(sp);
				field = row;
			} else {
				field = sp;
			}
			break;
		}
		case OBS_PROPERTY_FLOAT: {
			auto *sp = new QDoubleSpinBox;
			sp->setDecimals(obs_property_float_step(p) < 0.01 ? 3 : 2);
			sp->setRange(obs_property_float_min(p), obs_property_float_max(p));
			sp->setSingleStep(obs_property_float_step(p) > 0 ? obs_property_float_step(p) : 0.1);
			sp->setSuffix(QString::fromUtf8(obs_property_float_suffix(p) ? obs_property_float_suffix(p) : ""));
			sp->setValue(obs_data_get_double(s, name));
			QObject::connect(sp, &QDoubleSpinBox::valueChanged, [apply, key](double v) {
				apply([&](obs_data_t *d) { obs_data_set_double(d, key.toUtf8().constData(), v); });
			});
			if (obs_property_float_type(p) == OBS_NUMBER_SLIDER) {
				auto *row = new QWidget;
				auto *h = new QHBoxLayout(row);
				h->setContentsMargins(0, 0, 0, 0);
				auto *sl = new QSlider(Qt::Horizontal);
				const double step = sp->singleStep();
				sl->setRange(int(sp->minimum() / step), int(sp->maximum() / step));
				sl->setValue(int(sp->value() / step));
				QObject::connect(sl, &QSlider::valueChanged, sp, [sp, step](int v) { sp->setValue(v * step); });
				QObject::connect(sp, &QDoubleSpinBox::valueChanged, sl, [sl, step](double v) {
					QSignalBlocker b(sl);
					sl->setValue(int(v / step));
				});
				h->addWidget(sl, 1);
				h->addWidget(sp);
				field = row;
			} else {
				field = sp;
			}
			break;
		}
		case OBS_PROPERTY_TEXT: {
			if (obs_property_text_type(p) == OBS_TEXT_INFO) {
				auto *l = lbl(QString::fromUtf8(obs_data_get_string(s, name)).isEmpty() ? desc
													 : QString::fromUtf8(obs_data_get_string(s, name)),
					      "hint");
				l->setWordWrap(true);
				form->addRow(QString(), l);
				continue;
			}
			if (obs_property_text_type(p) == OBS_TEXT_MULTILINE) {
				auto *e = new QPlainTextEdit(QString::fromUtf8(obs_data_get_string(s, name)));
				e->setMaximumHeight(90);
				QObject::connect(e, &QPlainTextEdit::textChanged, [apply, key, e] {
					const QByteArray v = e->toPlainText().toUtf8();
					apply([&](obs_data_t *d) { obs_data_set_string(d, key.toUtf8().constData(), v.constData()); });
				});
				field = e;
			} else {
				auto *e = new QLineEdit(QString::fromUtf8(obs_data_get_string(s, name)));
				if (obs_property_text_type(p) == OBS_TEXT_PASSWORD)
					e->setEchoMode(QLineEdit::Password);
				QObject::connect(e, &QLineEdit::editingFinished, [apply, key, e] {
					const QByteArray v = e->text().toUtf8();
					apply([&](obs_data_t *d) { obs_data_set_string(d, key.toUtf8().constData(), v.constData()); });
				});
				field = e;
			}
			break;
		}
		case OBS_PROPERTY_LIST: {
			auto *c = new QComboBox;
			const obs_combo_format fmt = obs_property_list_format(p);
			const size_t n = obs_property_list_item_count(p);
			int cur = -1;
			for (size_t i = 0; i < n; ++i) {
				const QString label = QString::fromUtf8(obs_property_list_item_name(p, i));
				QVariant v;
				if (fmt == OBS_COMBO_FORMAT_INT) {
					v = qlonglong(obs_property_list_item_int(p, i));
					if (obs_data_get_int(s, name) == v.toLongLong())
						cur = int(i);
				} else if (fmt == OBS_COMBO_FORMAT_FLOAT) {
					v = obs_property_list_item_float(p, i);
					if (obs_data_get_double(s, name) == v.toDouble())
						cur = int(i);
				} else {
					v = QString::fromUtf8(obs_property_list_item_string(p, i));
					if (QString::fromUtf8(obs_data_get_string(s, name)) == v.toString())
						cur = int(i);
				}
				c->addItem(label, v);
			}
			if (cur >= 0)
				c->setCurrentIndex(cur);
			QObject::connect(c, &QComboBox::currentIndexChanged, [apply, key, c, fmt](int) {
				const QVariant v = c->currentData();
				apply([&](obs_data_t *d) {
					const QByteArray k = key.toUtf8();
					if (fmt == OBS_COMBO_FORMAT_INT)
						obs_data_set_int(d, k.constData(), v.toLongLong());
					else if (fmt == OBS_COMBO_FORMAT_FLOAT)
						obs_data_set_double(d, k.constData(), v.toDouble());
					else
						obs_data_set_string(d, k.constData(), v.toString().toUtf8().constData());
				});
			});
			field = c;
			break;
		}
		case OBS_PROPERTY_COLOR:
		case OBS_PROPERTY_COLOR_ALPHA: {
			auto *b = new QPushButton;
			b->setObjectName("ghost");
			const bool alpha = obs_property_get_type(p) == OBS_PROPERTY_COLOR_ALPHA;
			auto paint = [b](const QColor &c) {
				b->setText(c.name().toUpper());
				b->setStyleSheet(QString("QPushButton { background: %1; color: %2; border-radius: 10px; padding: 6px 12px; }")
							 .arg(c.name(), c.lightness() > 140 ? "#070B24" : "white"));
			};
			QColor c0 = toQColor(obs_data_get_int(s, name));
			if (!alpha)
				c0.setAlpha(255);
			paint(c0);
			QObject::connect(b, &QPushButton::clicked, [b, apply, key, alpha, paint, ref] {
				obs_data_t *cur = obs_source_get_settings(ref);
				QColor start = toQColor(obs_data_get_int(cur, key.toUtf8().constData()));
				obs_data_release(cur);
				if (!alpha)
					start.setAlpha(255);
				QColorDialog dlg(start, b->window());
				if (alpha)
					dlg.setOption(QColorDialog::ShowAlphaChannel);
				dlg.setStyleSheet("QWidget { background: #0B1238; color: white; }");
				if (dlg.exec() != QDialog::Accepted)
					return;
				const QColor c = dlg.currentColor();
				paint(c);
				apply([&](obs_data_t *d) { obs_data_set_int(d, key.toUtf8().constData(), fromQColor(c)); });
			});
			field = b;
			break;
		}
		case OBS_PROPERTY_PATH: {
			auto *row = new QWidget;
			auto *h = new QHBoxLayout(row);
			h->setContentsMargins(0, 0, 0, 0);
			auto *e = new QLineEdit(QString::fromUtf8(obs_data_get_string(s, name)));
			auto *pick = new QPushButton(T("Choisir…"));
			pick->setObjectName("ghost");
			h->addWidget(e, 1);
			h->addWidget(pick);
			const bool dir = obs_property_path_type(p) == OBS_PATH_DIRECTORY;
			const QString filter = QString::fromUtf8(obs_property_path_filter(p) ? obs_property_path_filter(p) : "");
			auto set = [apply, key](const QString &v) {
				apply([&](obs_data_t *d) { obs_data_set_string(d, key.toUtf8().constData(), v.toUtf8().constData()); });
			};
			QObject::connect(e, &QLineEdit::editingFinished, [e, set] { set(e->text()); });
			QObject::connect(pick, &QPushButton::clicked, [e, set, dir, filter, desc, pick] {
				const QString f = dir ? QFileDialog::getExistingDirectory(pick->window(), desc, e->text())
						      : QFileDialog::getOpenFileName(pick->window(), desc, e->text(), filter);
				if (f.isEmpty())
					return;
				e->setText(f);
				set(f);
			});
			field = row;
			break;
		}
		case OBS_PROPERTY_BUTTON: {
			auto *b = new QPushButton(desc);
			b->setObjectName("ghost");
			QObject::connect(b, &QPushButton::clicked, [ref, key] {
				obs_properties_t *pp = obs_source_properties(ref);
				if (obs_property_t *prop = obs_properties_get(pp, key.toUtf8().constData()))
					obs_property_button_clicked(prop, ref);
				obs_properties_destroy(pp);
			});
			form->addRow(QString(), b);
			continue;
		}
		default:
			continue; // groups, fonts, frame rates, editable lists: rare in filters
		}
		if (field) {
			field->setEnabled(obs_property_enabled(p));
			auto *l = lbl(desc, "formLabel");
			l->setWordWrap(true);
			l->setMaximumWidth(200);
			form->addRow(l, field);
		}
	}
	obs_data_release(s);
	return w;
}
