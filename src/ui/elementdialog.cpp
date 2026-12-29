#include "elementdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/elementsource.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

static const char *kStyle = R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 21px; font-weight: 300; }
QLabel#hint { color: #8E9AC8; font-size: 11px; }
QLabel#formLabel { color: #C9D3F5; font-size: 12px; }
QLabel#preview { background: #0D1846; border-radius: 16px; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit { background: #0D1846; border: 1px solid rgba(126,166,255,0.35); border-radius: 9px; padding: 5px 8px; }
QComboBox QAbstractItemView { background: #0D1846; selection-background-color: #1A5BFF; }
QPushButton#pill { background: #0D1846; border: 1px solid rgba(126,166,255,0.35); border-radius: 12px; padding: 6px 12px; text-align: left; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 13px; padding: 9px 18px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 13px; padding: 8px 14px; }
)";

static QLabel *lbl(const QString &t, const char *obj)
{
	auto *l = new QLabel(t);
	l->setObjectName(obj);
	return l;
}

static QString str(obs_data_t *s, const char *k) { return QString::fromUtf8(obs_data_get_string(s, k)); }
static void setStr(obs_data_t *s, const char *k, const QString &v) { obs_data_set_string(s, k, v.toUtf8().constData()); }

ElementDialog::ElementDialog(obs_data_t *settings, bool isNew, QWidget *parent) : QDialog(parent), m_s(settings)
{
	obs_data_addref(m_s);
	const QString kind = str(m_s, "kind");
	setWindowTitle(element::label(kind));
	setStyleSheet(theme::styleSheet() + kStyle);
	resize(820, 560);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(10);
	root->addWidget(lbl((isNew ? T("Ajouter : ") : T("Modifier : ")) + element::label(kind), "h1"));
	for (const element::Kind &k : element::kinds())
		if (k.id == kind) {
			auto *h = lbl(k.hint, "hint");
			h->setWordWrap(true);
			root->addWidget(h);
		}
	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);
	m_preview = new QLabel;
	m_preview->setObjectName("preview");
	m_preview->setMinimumSize(380, 300);
	m_preview->setAlignment(Qt::AlignCenter);
	cols->addWidget(m_preview, 1);
	auto *formHost = new QWidget;
	m_form = new QFormLayout(formHost);
	m_form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	m_form->setVerticalSpacing(8);
	cols->addWidget(formHost, 1);
	root->addLayout(cols, 1);
	build();

	auto *row = new QHBoxLayout;
	row->addStretch();
	auto *cancel = new QPushButton(T("Annuler"));
	cancel->setObjectName("ghost");
	auto *ok = new QPushButton(isNew ? T("Ajouter à la scène") : T("Appliquer"));
	ok->setObjectName("primary");
	row->addWidget(cancel);
	row->addWidget(ok);
	root->addLayout(row);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);

	m_timer = new QTimer(this);
	connect(m_timer, &QTimer::timeout, this, [this] {
		m_t += 0.05;
		redraw();
	});
	m_timer->start(50);
	redraw();
}

ElementDialog::~ElementDialog() { obs_data_release(m_s); }

void ElementDialog::build()
{
	const QString kind = str(m_s, "kind");
	auto line = [this](const QString &label, const char *key, const QString &placeholder = {}) {
		auto *e = new QLineEdit(str(m_s, key));
		e->setPlaceholderText(placeholder);
		m_form->addRow(lbl(label, "formLabel"), e);
		connect(e, &QLineEdit::textChanged, this, [this, key](const QString &v) { setStr(m_s, key, v); });
	};
	auto number = [this](const QString &label, const char *key, int lo, int hi, const QString &suffix = {}) {
		auto *sp = new QSpinBox;
		sp->setRange(lo, hi);
		sp->setValue(int(obs_data_get_int(m_s, key)));
		sp->setSuffix(suffix);
		m_form->addRow(lbl(label, "formLabel"), sp);
		connect(sp, &QSpinBox::valueChanged, this, [this, key](int v) { obs_data_set_int(m_s, key, v); });
	};
	auto choice = [this](const QString &label, const char *key, const QVector<QPair<QString, QString>> &items) {
		auto *c = new QComboBox;
		for (const auto &it : items)
			c->addItem(it.second, it.first);
		c->setCurrentIndex(std::max(0, c->findData(str(m_s, key))));
		m_form->addRow(lbl(label, "formLabel"), c);
		connect(c, &QComboBox::currentIndexChanged, this, [this, key, c](int) { setStr(m_s, key, c->currentData().toString()); });
	};
	auto colorBtn = [this](const QString &label, const char *key, bool allowNone) {
		auto *b = new QPushButton;
		b->setObjectName("pill");
		auto paint = [b, this, key] {
			const QString v = str(m_s, key);
			const QColor c = v.isEmpty() ? QColor() : QColor(v);
			QPixmap dot(36, 36);
			dot.fill(Qt::transparent);
			QPainter dp(&dot);
			dp.setRenderHint(QPainter::Antialiasing);
			dp.setPen(QPen(QColor(255, 255, 255, 200), 3));
			dp.setBrush(c.isValid() ? QBrush(c) : QBrush(Qt::NoBrush));
			dp.drawEllipse(QRectF(2, 2, 32, 32));
			dp.end();
			dot.setDevicePixelRatio(2);
			b->setIcon(QIcon(dot));
			b->setText(c.isValid() ? c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toUpper() : T("Aucune"));
		};
		paint();
		m_form->addRow(lbl(label, "formLabel"), b);
		connect(b, &QPushButton::clicked, this, [this, key, paint] {
			const QString v = str(m_s, key);
			QColorDialog pick(v.isEmpty() ? QColor("#1A5BFF") : QColor(v), this);
			pick.setOption(QColorDialog::ShowAlphaChannel);
			pick.setStyleSheet("QWidget { background: #0B1238; color: white; }");
			if (pick.exec() == QDialog::Accepted)
				setStr(m_s, key, pick.currentColor().name(QColor::HexArgb));
			paint();
		});
		if (allowNone) {
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			b->setToolTip(T("Clic droit : aucune couleur"));
			connect(b, &QWidget::customContextMenuRequested, this, [this, key, paint](const QPoint &) {
				setStr(m_s, key, QString());
				paint();
			});
		}
	};
	auto fontRow = [this] {
		auto *f = new QComboBox;
		f->addItem("Sora", "Sora");
		for (const QString &fam : QFontDatabase::families())
			if (fam != "Sora")
				f->addItem(fam, fam);
		f->setMaxVisibleItems(20);
		f->setCurrentIndex(std::max(0, f->findData(str(m_s, "font"))));
		m_form->addRow(lbl(T("Police"), "formLabel"), f);
		connect(f, &QComboBox::currentIndexChanged, this, [this, f](int) { setStr(m_s, "font", f->currentData().toString()); });
		auto *styleRow = new QHBoxLayout;
		auto *bold = new QCheckBox(T("Gras"));
		bold->setChecked(obs_data_get_bool(m_s, "bold"));
		auto *italic = new QCheckBox(T("Italique"));
		italic->setChecked(obs_data_get_bool(m_s, "italic"));
		styleRow->addWidget(bold);
		styleRow->addWidget(italic);
		styleRow->addStretch();
		m_form->addRow(QString(), styleRow);
		connect(bold, &QCheckBox::toggled, this, [this](bool on) { obs_data_set_bool(m_s, "bold", on); });
		connect(italic, &QCheckBox::toggled, this, [this](bool on) { obs_data_set_bool(m_s, "italic", on); });
	};

	if (kind == "horloge") {
		choice(T("Affichage"), "format",
		       {{"HH:mm", T("Heures et minutes (14:05)")},
			{"HH:mm:ss", T("Avec les secondes (14:05:32)")},
			{"h:mm AP", T("Matin / après-midi (2:05 PM)")},
			{"date", T("La date (lundi 29 décembre)")}});
		line(T("Petit titre"), "label", T("facultatif, ex. « Kinshasa »"));
	} else if (kind == "rebours") {
		line(T("Durée ou heure"), "target", T("300 = 5 minutes, ou 10:30 pour une heure précise"));
		line(T("Petit titre"), "label", T("ex. « Le culte commence dans »"));
		line(T("À la fin, afficher"), "text", T("ex. « C'est parti ! »"));
	} else if (kind == "chrono") {
		line(T("Petit titre"), "label", T("ex. « Temps de parole »"));
	} else if (kind == "forme") {
		choice(T("Forme"), "shape",
		       {{"rectangle", T("Rectangle")}, {"arrondi", T("Coins arrondis")}, {"cercle", T("Rond / ovale")},
			{"triangle", T("Triangle")}, {"ligne", T("Ligne")}, {"fleche", T("Flèche")}, {"etoile", T("Étoile")}});
		number(T("Arrondi"), "radius", 0, 500, " px");
		number(T("Bordure"), "border", 0, 80, " px");
	} else if (kind == "degrade") {
		number(T("Direction"), "angle", 0, 359, "°");
	} else if (kind == "qr") {
		line(T("Lien ou texte"), "url", "https://");
		line(T("Sous le code"), "label", T("ex. « Faire un don »"));
	} else if (kind == "defilant") {
		auto *e = new QPlainTextEdit(str(m_s, "text"));
		e->setMaximumHeight(80);
		m_form->addRow(lbl(T("Texte"), "formLabel"), e);
		connect(e, &QPlainTextEdit::textChanged, this, [this, e] { setStr(m_s, "text", e->toPlainText().simplified()); });
		line(T("Étiquette"), "label", T("ex. « INFO », vide = aucune"));
		number(T("Vitesse"), "speed", 10, 1000, " px/s");
	} else if (kind == "visualiseur") {
		QVector<QPair<QString, QString>> sources = {{QString(), T("Choisir un micro ou un son…")}};
		obs_enum_sources(
			[](void *p, obs_source_t *src) {
				if ((obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO) && !obs_source_is_hidden(src)) {
					const QString n = QString::fromUtf8(obs_source_get_name(src));
					static_cast<QVector<QPair<QString, QString>> *>(p)->append({n, n});
				}
				return true;
			},
			&sources);
		choice(T("Écoute"), "audio", sources);
		choice(T("Style"), "style", {{"barres", T("Barres")}, {"onde", T("Onde")}, {"cercle", T("Cercle")}});
	}

	const bool hasText = kind == "horloge" || kind == "rebours" || kind == "chrono" || kind == "defilant" || kind == "qr";
	if (hasText)
		fontRow();
	if (kind == "forme") {
		colorBtn(T("Couleur"), "color", false);
		colorBtn(T("Couleur de la bordure"), "color2", false);
	} else if (kind == "degrade") {
		colorBtn(T("Première couleur"), "color", false);
		colorBtn(T("Seconde couleur"), "color2", false);
	} else if (kind == "qr") {
		colorBtn(T("Couleur du texte"), "color2", false);
	} else if (kind == "visualiseur") {
		colorBtn(T("Couleur du haut"), "color", false);
		colorBtn(T("Couleur du bas"), "color2", false);
		colorBtn(T("Fond"), "bg", true);
	} else {
		colorBtn(T("Texte"), "color", false);
		colorBtn(T("Ruban / étiquette"), "color2", true);
		colorBtn(T("Fond"), "bg", true);
	}
	auto *sizeRow = new QHBoxLayout;
	auto *w = new QSpinBox;
	w->setRange(8, 3840);
	w->setValue(int(obs_data_get_int(m_s, "w")));
	auto *h = new QSpinBox;
	h->setRange(2, 2160);
	h->setValue(int(obs_data_get_int(m_s, "h")));
	sizeRow->addWidget(w, 1);
	sizeRow->addWidget(lbl("×", "formLabel"));
	sizeRow->addWidget(h, 1);
	m_form->addRow(lbl(T("Taille (px)"), "formLabel"), sizeRow);
	connect(w, &QSpinBox::valueChanged, this, [this](int v) { obs_data_set_int(m_s, "w", v); });
	connect(h, &QSpinBox::valueChanged, this, [this](int v) { obs_data_set_int(m_s, "h", v); });
	auto *note = lbl(T("Sur l'image, l'élément s'agrandit et se tourne ensuite à la souris, comme une photo."), "hint");
	note->setWordWrap(true);
	m_form->addRow(QString(), note);
}

void ElementDialog::redraw()
{
	const QImage img = element::draw(m_s, m_t);
	QImage board(m_preview->size() * devicePixelRatioF(), QImage::Format_ARGB32_Premultiplied);
	board.setDevicePixelRatio(devicePixelRatioF());
	board.fill(Qt::transparent);
	QPainter p(&board);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	// Checkerboard, so transparent parts show.
	const QSizeF area = m_preview->size();
	const double k = std::min((area.width() - 40) / img.width(), (area.height() - 40) / img.height());
	const QSizeF sz(img.width() * k, img.height() * k);
	const QRectF r((area.width() - sz.width()) / 2, (area.height() - sz.height()) / 2, sz.width(), sz.height());
	for (int y = 0; y < int(r.height()); y += 12)
		for (int x = 0; x < int(r.width()); x += 12)
			p.fillRect(QRectF(r.x() + x, r.y() + y, std::min(12.0, r.width() - x), std::min(12.0, r.height() - y)),
				   ((x + y) / 12) % 2 ? QColor(255, 255, 255, 18) : QColor(255, 255, 255, 8));
	p.drawImage(r, img);
	p.end();
	m_preview->setPixmap(QPixmap::fromImage(board));
}

obs_source_t *ElementDialog::create(const QString &kind, QWidget *parent)
{
	obs_data_t *d = element::defaults(kind);
	ElementDialog dlg(d, true, parent);
	obs_source_t *src = nullptr;
	if (dlg.exec() == QDialog::Accepted)
		src = obs_source_create("studiospace_element", element::label(kind).toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	return src;
}

bool ElementDialog::edit(obs_source_t *src, QWidget *parent)
{
	obs_data_t *d = obs_source_get_settings(src);
	obs_data_t *copy = obs_data_create();
	obs_data_apply(copy, d);
	obs_data_release(d);
	ElementDialog dlg(copy, false, parent);
	const bool ok = dlg.exec() == QDialog::Accepted;
	if (ok)
		obs_source_update(src, copy);
	obs_data_release(copy);
	return ok;
}
