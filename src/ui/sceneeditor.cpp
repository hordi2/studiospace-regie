#include "sceneeditor.h"
#include "addsourcedialog.h"
#include "i18n.h"
#include "scenecanvas.h"
#include "sourcetunedialog.h"
#include "theme.h"
#include "core/framesource.h"
#include "core/elementsource.h"
#include "elementdialog.h"
#include "filtersdialog.h"
#include "core/studio.h"
#include <QApplication>
#include <QCheckBox>
#include <QStyle>
#include <QUrl>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QPainter>
#include <QFontMetrics>
#include <QFileInfo>
#include <QDir>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <graphics/matrix4.h>
#include <cmath>
#include <cstring>

static const char *kStyle = R"(
QDialog { background: #070B24; }
QFrame#col { background: #0D1846; border-radius: 18px; }
QLabel#h1 { font-family: "Sora"; font-size: 21px; font-weight: 300; }
QLabel#eyebrow { color: #7EA6FF; font-size: 10px; font-weight: 700; letter-spacing: 2px; }
QLabel#hint { color: #8E9AC8; font-size: 11px; }
QLabel#air { background: #FF3D57; color: white; border-radius: 11px; padding: 3px 12px; font-weight: 700; font-size: 11px; }
QLabel#prev { background: #22C55E; color: #070B24; border-radius: 11px; padding: 3px 12px; font-weight: 700; font-size: 11px; }
QLabel#idle { background: rgba(255,255,255,0.08); color: #C9D3F5; border-radius: 11px; padding: 3px 12px; font-size: 11px; }
QLineEdit, QComboBox, QDoubleSpinBox, QSpinBox { background: #070B24; border: 1px solid rgba(126,166,255,0.35); border-radius: 9px; padding: 5px 8px; }
QComboBox QAbstractItemView { background: #0D1846; selection-background-color: #1A5BFF; }
QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { border-radius: 10px; padding: 7px 8px; margin: 1px 0; }
QListWidget::item:selected { background: #1A5BFF; color: white; }
QListWidget::item:hover:!selected { background: rgba(126,166,255,0.14); }
QPushButton#add { background: #142363; border: 1px solid rgba(126,166,255,0.30); border-radius: 12px; padding: 9px 6px; font-weight: 600; text-align: center; }
QPushButton#add:hover { background: #1A5BFF; }
QPushButton#tool { background: #142363; border: none; border-radius: 9px; padding: 6px 8px; min-width: 26px; }
QPushButton#tool:hover { background: #1A5BFF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 13px; padding: 9px 18px; font-weight: 700; }
QPushButton#live { background: #FF3D57; border: none; border-radius: 13px; padding: 9px 18px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 13px; padding: 8px 14px; }
QSlider::groove:horizontal { height: 4px; background: rgba(255,255,255,0.14); border-radius: 2px; }
QSlider::sub-page:horizontal { background: #1A5BFF; border-radius: 2px; }
QSlider::handle:horizontal { background: white; width: 14px; margin: -6px 0; border-radius: 7px; }
QCheckBox { spacing: 8px; }
)";

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	return l;
}

static uint32_t canvasW()
{
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	return ovi.base_width ? ovi.base_width : 1920;
}

static uint32_t canvasH()
{
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	return ovi.base_height ? ovi.base_height : 1080;
}

// What a source is, for its icon and its line in the lists.
QString sourceKind(obs_source_t *src, QString *glyph)
{
	const char *id = obs_source_get_unversioned_id(src);
	const QString s = QString::fromUtf8(id ? id : "");
	QString g = "◉", k = T("Source");
	if (!(obs_source_get_output_flags(src) & OBS_SOURCE_VIDEO)) {
		g = "♪";
		k = T("Son");
	} else if (obs_scene_from_source(src)) {
		g = "▦";
		k = T("Scène");
	} else if (element::isElement(src)) {
		const QString kind = element::kindOf(src);
		for (const element::Kind &e : element::kinds())
			if (e.id == kind)
				g = e.glyph;
		k = element::label(kind);
	} else if (SceneEditor::isText(src)) {
		g = "T";
		k = T("Texte");
	} else if (s == "image_source" || s == "slideshow") {
		g = "▣";
		k = s == "slideshow" ? T("Diaporama") : T("Photo");
	} else if (s == "ffmpeg_source") {
		obs_data_t *d = obs_source_get_settings(src);
		const bool local = obs_data_get_bool(d, "is_local_file");
		obs_data_release(d);
		g = local ? "▶" : "⛓";
		k = local ? T("Vidéo") : T("Lien vidéo");
	} else if (s == "browser_source") {
		g = "⛓";
		k = T("Page web");
	} else if (s.startsWith("text_")) {
		g = "T";
		k = T("Texte");
	} else if (s.startsWith("color_source")) {
		g = "■";
		k = T("Couleur");
	} else if (s.contains("capture") || s.contains("input") || s.contains("avcapture") || s == "v4l2_input") {
		g = "◉";
		k = T("Caméra");
	}
	if (glyph)
		*glyph = g;
	return k;
}

static bool isTextSource(obs_source_t *src)
{
	return SceneEditor::isText(src);
}

// Text elements ----------------------------------------------------------

static QString textFile(const QString &text, int size)
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/textes";
	QDir().mkpath(dir);
	const QByteArray key = QCryptographicHash::hash((text + QString::number(size)).toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
	return dir + "/texte_" + QString::fromLatin1(key) + ".png";
}

static QString drawText(const QString &text, int size)
{
	const QString file = textFile(text, size);
	if (QFileInfo::exists(file))
		return file;
	QFont f("Sora");
	f.setWeight(QFont::Bold);
	f.setPixelSize(size);
	const QFontMetrics fm(f);
	const QStringList lines = text.split('\n');
	int w = 1;
	for (const QString &l : lines)
		w = std::max(w, fm.horizontalAdvance(l));
	const int pad = size / 4, lineH = fm.height();
	QImage img(w + pad * 2, lineH * int(lines.size()) + pad * 2, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setFont(f);
	for (int i = 0; i < lines.size(); ++i) {
		const QPointF at(pad, pad + i * lineH + fm.ascent());
		// A soft shadow so white words read on a bright picture.
		p.setPen(QColor(0, 0, 0, 110));
		p.drawText(at + QPointF(size * 0.03, size * 0.04), lines[i]);
		p.setPen(Qt::white);
		p.drawText(at, lines[i]);
	}
	p.end();
	img.save(file);
	return file;
}

bool SceneEditor::isText(obs_source_t *src)
{
	if (!src)
		return false;
	const char *id = obs_source_get_unversioned_id(src);
	if (id && strncmp(id, "text_", 5) == 0)
		return true;
	obs_data_t *d = obs_source_get_settings(src);
	const bool ours = obs_data_has_user_value(d, "studiospace_texte");
	obs_data_release(d);
	return ours;
}

obs_source_t *SceneEditor::createText(const QString &name, const QString &text, int size)
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "file", drawText(text, size).toUtf8().constData());
	obs_data_set_string(d, "studiospace_texte", text.toUtf8().constData());
	obs_data_set_int(d, "studiospace_taille", size);
	obs_source_t *src = obs_source_create("image_source", name.toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	return src;
}

QString SceneEditor::textOf(obs_source_t *src)
{
	obs_data_t *d = obs_source_get_settings(src);
	const QString t = QString::fromUtf8(obs_data_has_user_value(d, "studiospace_texte")
						    ? obs_data_get_string(d, "studiospace_texte")
						    : obs_data_get_string(d, "text"));
	obs_data_release(d);
	return t;
}

void SceneEditor::setText(obs_source_t *src, const QString &text)
{
	obs_data_t *cur = obs_source_get_settings(src);
	const bool ours = obs_data_has_user_value(cur, "studiospace_texte");
	const int size = int(obs_data_get_int(cur, "studiospace_taille"));
	obs_data_release(cur);
	obs_data_t *u = obs_data_create();
	if (ours) {
		obs_data_set_string(u, "file", drawText(text, size > 0 ? size : 110).toUtf8().constData());
		obs_data_set_string(u, "studiospace_texte", text.toUtf8().constData());
	} else {
		obs_data_set_string(u, "text", text.toUtf8().constData());
	}
	obs_source_update(src, u);
	obs_data_release(u);
}

SceneEditor::SceneEditor(Studio *studio, int shot, QWidget *parent) : QDialog(parent), m_studio(studio)
{
	setWindowTitle(T("Composer la scène"));
	setStyleSheet(theme::styleSheet() + kStyle);
	setAttribute(Qt::WA_DeleteOnClose, false);
	resize(1560, 900);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 14);
	root->setSpacing(12);

	// Top: which scene, its state, quick actions.
	auto *top = new QHBoxLayout;
	top->setSpacing(10);
	top->addWidget(lbl(T("Composer la scène"), "h1"));
	m_scenes = new QComboBox;
	m_scenes->setMinimumWidth(300);
	m_scenes->setEditable(true);
	m_scenes->setInsertPolicy(QComboBox::NoInsert);
	m_scenes->completer()->setFilterMode(Qt::MatchContains);
	m_scenes->completer()->setCompletionMode(QCompleter::PopupCompletion);
	m_scenes->setToolTip(T("Toutes les scènes (tapez pour chercher parmi des centaines)"));
	top->addWidget(m_scenes);
	auto *newScene = new QPushButton(T("＋  Nouvelle scène"));
	newScene->setObjectName("ghost");
	auto *dupScene = new QPushButton(T("Dupliquer"));
	dupScene->setObjectName("ghost");
	auto *renScene = new QPushButton(T("Renommer"));
	renScene->setObjectName("ghost");
	top->addWidget(newScene);
	top->addWidget(dupScene);
	top->addWidget(renScene);
	top->addStretch();
	m_onAir = new QLabel;
	top->addWidget(m_onAir);
	auto *toPreview = new QPushButton(T("Mettre en aperçu"));
	toPreview->setObjectName("primary");
	auto *toAir = new QPushButton(T("À l'antenne"));
	toAir->setObjectName("live");
	top->addWidget(toPreview);
	top->addWidget(toAir);
	root->addLayout(top);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(12);

	// Left: add.
	auto *left = new QFrame;
	left->setObjectName("col");
	left->setFixedWidth(270);
	auto *lv = new QVBoxLayout(left);
	lv->setContentsMargins(14, 14, 14, 14);
	lv->setSpacing(8);
	lv->addWidget(lbl(T("AJOUTER À LA SCÈNE"), "eyebrow"));
	auto *grid = new QGridLayout;
	grid->setSpacing(6);
	auto addBtn = [&](const QString &t, int r, int c, auto fn) {
		auto *b = new QPushButton(t);
		b->setObjectName("add");
		grid->addWidget(b, r, c);
		connect(b, &QPushButton::clicked, this, fn);
		return b;
	};
	addBtn(T("▣  Photo / vidéo"), 0, 0, [this] { addPhotoOrVideo(); });
	addBtn(T("⛓  Lien"), 0, 1, [this] { addLink(); });
	addBtn(T("T  Texte"), 1, 0, [this] { addText(); });
	addBtn(T("■  Couleur"), 1, 1, [this] { addColor(); });
	addBtn(T("▦  Scène"), 2, 0, [this] { addScene(); });
	addBtn(T("◷  Élément…"), 2, 1, [this] { elementMenu(); });
	auto *newSrc = addBtn(T("◉  Caméra, téléphone, invité, écran, son…"), 3, 0, [this] { addNewSource(); });
	grid->removeWidget(newSrc);
	grid->addWidget(newSrc, 3, 0, 1, 2);
	auto *sceneFilters = addBtn(T("✦  Filtres de la scène"), 4, 0, [this] {
		if (obs_source_t *src = m_studio->shotSource(m_shot)) {
			FiltersDialog dlg(src, this);
			dlg.exec();
		}
	});
	grid->removeWidget(sceneFilters);
	grid->addWidget(sceneFilters, 4, 0, 1, 2);
	lv->addLayout(grid);
	lv->addSpacing(6);
	lv->addWidget(lbl(T("SOURCES DÉJÀ BRANCHÉES"), "eyebrow"));
	auto *srcHint = lbl(T("Glissez une source sur l'image, ou double-cliquez."), "hint");
	srcHint->setWordWrap(true);
	lv->addWidget(srcHint);
	m_sourceFilter = new QLineEdit;
	m_sourceFilter->setPlaceholderText(T("Chercher une source"));
	lv->addWidget(m_sourceFilter);
	m_sources = new QListWidget;
	m_sources->setDragEnabled(true);
	m_sources->setDragDropMode(QAbstractItemView::DragOnly);
	m_sources->setSelectionMode(QAbstractItemView::SingleSelection);
	lv->addWidget(m_sources, 1);
	cols->addWidget(left);

	// Middle: the picture.
	auto *mid = new QVBoxLayout;
	mid->setSpacing(8);
	m_canvas = new SceneCanvas(studio);
	mid->addWidget(m_canvas, 1);
	auto *hintRow = new QHBoxLayout;
	auto *hint = lbl(T("Glisser = déplacer  ·  coins = agrandir / réduire  ·  côtés = élargir  ·  rond = tourner  ·  "
			   "Alt + côté = rogner  ·  molette = taille, Maj + molette = tourner  ·  double-clic = plein écran  ·  "
			   "Ctrl / Cmd = sans aimant"),
			 "hint");
	hint->setWordWrap(true);
	hintRow->addWidget(hint, 1);
	auto *undoB = new QPushButton("↶");
	undoB->setObjectName("tool");
	undoB->setToolTip(T("Annuler (Ctrl / Cmd + Z)"));
	auto *redoB = new QPushButton("↷");
	redoB->setObjectName("tool");
	redoB->setToolTip(T("Rétablir (Ctrl / Cmd + Maj + Z)"));
	hintRow->addWidget(undoB);
	hintRow->addWidget(redoB);
	mid->addLayout(hintRow);
	cols->addLayout(mid, 1);

	// Right: layers, numbers, frame.
	auto *rightScroll = new QScrollArea;
	rightScroll->setWidgetResizable(true);
	rightScroll->setFrameShape(QFrame::NoFrame);
	rightScroll->setFixedWidth(372);
	rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	rightScroll->setStyleSheet("QScrollArea { background: transparent; } QScrollArea > QWidget > QWidget { background: transparent; }");
	auto *right = new QFrame;
	right->setObjectName("col");
	auto *rv = new QVBoxLayout(right);
	rv->setContentsMargins(14, 14, 14, 14);
	rv->setSpacing(8);
	rv->addWidget(lbl(T("CALQUES  ·  le premier est devant"), "eyebrow"));
	m_layers = new QListWidget;
	m_layers->setMinimumHeight(190);
	rv->addWidget(m_layers);
	auto *orderRow = new QHBoxLayout;
	orderRow->setSpacing(4);
	const struct { const char *glyph, *tip; int how; } orders[] = {{"⤒", "Tout devant", 0}, {"▲", "Monter d'un cran", 1},
									     {"▼", "Descendre d'un cran", 2}, {"⤓", "Tout derrière", 3}};
	for (const auto &o : orders) {
		auto *b = new QPushButton(QString::fromUtf8(o.glyph));
		b->setObjectName("tool");
		b->setToolTip(T(o.tip));
		const int how = o.how;
		connect(b, &QPushButton::clicked, this, [this, how] { order(how); });
		orderRow->addWidget(b);
	}
	orderRow->addStretch();
	auto *eye = new QPushButton("👁");
	eye->setObjectName("tool");
	eye->setToolTip(T("Cacher / montrer"));
	auto *lock = new QPushButton("🔒");
	lock->setObjectName("tool");
	lock->setToolTip(T("Verrouiller : l'élément ne bouge plus à la souris"));
	auto *del = new QPushButton("🗑");
	del->setObjectName("tool");
	del->setToolTip(T("Retirer de la scène (la source reste dans la bibliothèque)"));
	orderRow->addWidget(eye);
	orderRow->addWidget(lock);
	orderRow->addWidget(del);
	rv->addLayout(orderRow);

	m_props = new QFrame;
	auto *pv = new QVBoxLayout(m_props);
	pv->setContentsMargins(0, 8, 0, 0);
	pv->setSpacing(7);
	m_propTitle = lbl("", "eyebrow");
	pv->addWidget(m_propTitle);
	auto *nums = new QGridLayout;
	nums->setHorizontalSpacing(6);
	nums->setVerticalSpacing(5);
	auto spin = [this](double lo, double hi, const QString &suffix) {
		auto *s = new QDoubleSpinBox;
		s->setRange(lo, hi);
		s->setDecimals(0);
		s->setSuffix(suffix);
		s->setKeyboardTracking(false);
		return s;
	};
	m_x = spin(-8000, 8000, " px");
	m_y = spin(-8000, 8000, " px");
	m_w = spin(8, 16000, " px");
	m_h = spin(8, 16000, " px");
	m_rot = spin(-180, 180, "°");
	nums->addWidget(lbl("X", "hint"), 0, 0);
	nums->addWidget(m_x, 0, 1);
	nums->addWidget(lbl("Y", "hint"), 0, 2);
	nums->addWidget(m_y, 0, 3);
	nums->addWidget(lbl(T("L"), "hint"), 1, 0);
	nums->addWidget(m_w, 1, 1);
	nums->addWidget(lbl(T("H"), "hint"), 1, 2);
	nums->addWidget(m_h, 1, 3);
	nums->addWidget(lbl("↻", "hint"), 2, 0);
	nums->addWidget(m_rot, 2, 1);
	pv->addLayout(nums);
	auto *fits = new QGridLayout;
	fits->setSpacing(4);
	const struct { const char *label, *key; } fitList[] = {{"Plein écran", "full"},   {"Centrer", "center"},
							       {"Moitié gauche", "left"}, {"Moitié droite", "right"},
							       {"Incrustation ↘", "pip"},  {"Remettre droit", "straight"}};
	int fi = 0;
	for (const auto &f : fitList) {
		auto *b = new QPushButton(T(f.label));
		b->setObjectName("tool");
		const QString key = f.key;
		connect(b, &QPushButton::clicked, this, [this, key] { applyFit(key); });
		fits->addWidget(b, fi / 2, fi % 2);
		++fi;
	}
	pv->addLayout(fits);

	pv->addSpacing(6);
	pv->addWidget(lbl(T("CADRE ET MASQUE"), "eyebrow"));
	m_shape = new QComboBox;
	m_shape->addItems({T("Rectangle"), T("Coins arrondis"), T("Cercle / ellipse")});
	pv->addWidget(m_shape);
	auto sliderRow = [&](const QString &name, int lo, int hi) {
		auto *row = new QHBoxLayout;
		auto *l = lbl(name, "hint");
		l->setFixedWidth(70);
		row->addWidget(l);
		auto *s = new QSlider(Qt::Horizontal);
		s->setRange(lo, hi);
		row->addWidget(s, 1);
		pv->addLayout(row);
		return s;
	};
	m_radius = sliderRow(T("Arrondi"), 0, 400);
	m_border = sliderRow(T("Bordure"), 0, 60);
	m_opacity = sliderRow(T("Opacité"), 0, 100);
	m_borderColor = new QPushButton(T("Couleur de la bordure"));
	m_borderColor->setObjectName("tool");
	pv->addWidget(m_borderColor);
	auto *maskRow = new QHBoxLayout;
	m_mask = new QPushButton(T("Masque image…"));
	m_mask->setObjectName("tool");
	m_mask->setToolTip(T("Une image PNG ou JPG : le blanc (ou l'opaque) reste visible, le noir (ou le transparent) disparaît."));
	m_maskClear = new QPushButton(T("Retirer"));
	m_maskClear->setObjectName("tool");
	maskRow->addWidget(m_mask, 1);
	maskRow->addWidget(m_maskClear);
	pv->addLayout(maskRow);
	m_maskInvert = new QCheckBox(T("Inverser le masque"));
	pv->addWidget(m_maskInvert);
	auto *props = new QPushButton(T("Réglages de la source (couleur, son, fond vert…)"));
	props->setObjectName("tool");
	pv->addWidget(props);
	rv->addWidget(m_props);
	rv->addStretch();
	rightScroll->setWidget(right);
	cols->addWidget(rightScroll);
	root->addLayout(cols, 1);

	// Bottom: the scene's own transition.
	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(10);
	bottom->addWidget(lbl(T("TRANSITION POUR ARRIVER SUR CETTE SCÈNE"), "eyebrow"));
	m_transition = new QComboBox;
	m_transition->addItem(T("Celle de la régie"), QString());
	for (const auto &c : Studio::allTransitions())
		m_transition->addItem(c.family + "  ·  " + c.label, c.key);
	m_transition->setMinimumWidth(330);
	bottom->addWidget(m_transition);
	m_transMs = new QSpinBox;
	m_transMs->setRange(0, 5000);
	m_transMs->setSingleStep(100);
	m_transMs->setSuffix(" ms");
	m_transMs->setSpecialValueText(T("durée de la régie"));
	bottom->addWidget(m_transMs);
	auto *allTrans = new QPushButton(T("Voir toutes les transitions…"));
	allTrans->setObjectName("ghost");
	bottom->addWidget(allTrans);
	bottom->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("ghost");
	bottom->addWidget(close);
	root->addLayout(bottom);

	// Wiring ---------------------------------------------------------------
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(undoB, &QPushButton::clicked, m_canvas, &SceneCanvas::undo);
	connect(redoB, &QPushButton::clicked, m_canvas, &SceneCanvas::redo);
	connect(m_scenes, qOverload<int>(&QComboBox::activated), this, [this](int i) {
		setShot(m_scenes->itemData(i).toInt());
	});
	connect(newScene, &QPushButton::clicked, this, [this] {
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Nouvelle scène"), T("Nom de la scène"), QLineEdit::Normal,
							   QString(T("Scène %1")).arg(m_studio->shots().size() + 1), &ok);
		if (ok && !name.trimmed().isEmpty())
			setShot(m_studio->addScene(name.trimmed()));
	});
	connect(dupScene, &QPushButton::clicked, this, [this] {
		const int i = m_studio->duplicateScene(m_shot);
		if (i >= 0)
			setShot(i);
	});
	connect(renScene, &QPushButton::clicked, this, [this] {
		if (m_shot < 0)
			return;
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Renommer la scène"), T("Nom de la scène"), QLineEdit::Normal,
							   m_studio->shots()[m_shot].name, &ok);
		if (ok)
			m_studio->renameShot(m_shot, name);
	});
	connect(toPreview, &QPushButton::clicked, this, [this] { m_studio->setPreview(m_shot); });
	connect(toAir, &QPushButton::clicked, this, [this] {
		if (m_studio->program() == m_shot)
			return;
		m_studio->setPreview(m_shot);
		m_studio->autoTransition();
	});
	connect(m_studio, &Studio::shotsChanged, this, [this] {
		refreshScenes();
		refreshState();
	});
	connect(m_studio, &Studio::programChanged, this, &SceneEditor::refreshState);
	connect(m_studio, &Studio::previewChanged, this, &SceneEditor::refreshState);
	connect(m_studio, &Studio::libraryChanged, this, &SceneEditor::refreshSources);
	connect(m_studio, &Studio::sceneChanged, this, [this](int s) {
		if (s == m_shot) {
			refreshLayers();
			refreshSources();
		}
	});
	connect(m_sourceFilter, &QLineEdit::textChanged, this, &SceneEditor::refreshSources);
	connect(m_sources, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
		obs_source_t *s = obs_get_source_by_name(it->data(Qt::UserRole).toString().toUtf8().constData());
		if (s) {
			addSource(s);
			obs_source_release(s);
		}
	});
	connect(m_canvas, &SceneCanvas::dropped, this, [this](const QString &name, QPointF at) {
		obs_source_t *s = obs_get_source_by_name(name.toUtf8().constData());
		if (s) {
			addSource(s, &at);
			obs_source_release(s);
		}
	});
	connect(m_canvas, &SceneCanvas::selectionChanged, this, [this] {
		refreshLayers();
		refreshProps();
	});
	connect(m_canvas, &SceneCanvas::edited, this, [this] {
		refreshLayers();
		refreshProps();
	});
	connect(m_canvas, &SceneCanvas::deleteWanted, this, &SceneEditor::removeSelected);
	connect(m_canvas, &SceneCanvas::duplicateWanted, this, &SceneEditor::duplicateSelected);
	connect(m_canvas, &SceneCanvas::contextMenuWanted, this, &SceneEditor::itemMenu);
	connect(m_layers, &QListWidget::currentRowChanged, this, [this](int row) {
		if (m_sync || row < 0)
			return;
		auto *it = static_cast<obs_sceneitem_t *>(m_layers->item(row)->data(Qt::UserRole).value<void *>());
		m_canvas->select(it);
	});
	connect(m_layers, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *li) {
		auto *it = static_cast<obs_sceneitem_t *>(li->data(Qt::UserRole).value<void *>());
		if (!it)
			return;
		obs_source_t *src = frame::childOf(obs_sceneitem_get_source(it));
		if (isTextSource(src))
			editText(it);
		else if (element::isElement(src))
			ElementDialog::edit(src, this);
	});
	connect(eye, &QPushButton::clicked, this, [this] {
		if (obs_sceneitem_t *it = m_canvas->selected()) {
			m_canvas->beginEdit();
			obs_sceneitem_set_visible(it, !obs_sceneitem_visible(it));
			m_canvas->endEdit();
		}
	});
	connect(lock, &QPushButton::clicked, this, [this] {
		if (obs_sceneitem_t *it = m_canvas->selected()) {
			m_canvas->beginEdit();
			obs_sceneitem_set_locked(it, !obs_sceneitem_locked(it));
			m_canvas->endEdit();
			m_canvas->update();
		}
	});
	connect(del, &QPushButton::clicked, this, &SceneEditor::removeSelected);
	connect(props, &QPushButton::clicked, this, [this] {
		if (obs_sceneitem_t *it = m_canvas->selected()) {
			obs_source_t *src = frame::childOf(obs_sceneitem_get_source(it));
			if (isTextSource(src)) {
				editText(it);
				return;
			}
			if (element::isElement(src)) {
				ElementDialog::edit(src, this);
				return;
			}
			if (obs_scene_from_source(src)) {
				FiltersDialog fd(src, this);
				fd.exec();
				return;
			}
			SourceTuneDialog dlg(src, this);
			dlg.exec();
		}
	});

	// Numbers typed by hand.
	auto numbers = [this] {
		obs_sceneitem_t *it = m_canvas->selected();
		if (m_sync || !it)
			return;
		m_canvas->beginEdit();
		vec2 b = {float(m_w->value()), float(m_h->value())};
		vec2 pos = {float(m_x->value() + b.x / 2), float(m_y->value() + b.y / 2)};
		obs_sceneitem_set_bounds(it, &b);
		obs_sceneitem_set_pos(it, &pos);
		obs_sceneitem_set_rot(it, float(m_rot->value()));
		m_canvas->endEdit();
		m_canvas->update();
	};
	for (QDoubleSpinBox *s : {m_x, m_y, m_w, m_h, m_rot})
		connect(s, &QDoubleSpinBox::valueChanged, this, numbers);

	connect(m_shape, qOverload<int>(&QComboBox::activated), this, [this](int i) { setFrameValue("shape", i); });
	connect(m_radius, &QSlider::sliderReleased, this, [this] { setFrameValue("radius", m_radius->value()); });
	connect(m_border, &QSlider::sliderReleased, this, [this] { setFrameValue("border", m_border->value()); });
	connect(m_opacity, &QSlider::sliderReleased, this, [this] { setFrameValue("opacity", m_opacity->value() / 100.0); });
	// Live while dragging the sliders, when the element already has a frame.
	auto live = [this](const char *key, double v) {
		obs_sceneitem_t *it = m_canvas->selected();
		if (m_sync || !it || !frame::isFrame(obs_sceneitem_get_source(it)))
			return;
		obs_data_t *d = obs_data_create();
		obs_data_set_double(d, key, v);
		obs_source_update(obs_sceneitem_get_source(it), d);
		obs_data_release(d);
	};
	connect(m_radius, &QSlider::valueChanged, this, [live](int v) { live("radius", v); });
	connect(m_border, &QSlider::valueChanged, this, [live](int v) { live("border", v); });
	connect(m_opacity, &QSlider::valueChanged, this, [live](int v) { live("opacity", v / 100.0); });
	for (QSlider *s : {m_radius, m_border, m_opacity})
		connect(s, &QSlider::actionTriggered, this, [this, s](int a) {
			// Clicks on the groove (not drags) also count.
			if (a != QAbstractSlider::SliderMove)
				QTimer::singleShot(0, this, [this, s] {
					if (!s->isSliderDown()) {
						const char *k = s == m_radius ? "radius" : s == m_border ? "border" : "opacity";
						setFrameValue(k, s == m_opacity ? s->value() / 100.0 : s->value());
					}
				});
		});
	connect(m_borderColor, &QPushButton::clicked, this, [this] {
		QColorDialog dlg(Qt::white, this);
		dlg.setOption(QColorDialog::ShowAlphaChannel);
		dlg.setStyleSheet("QWidget { background: #0D1846; color: white; }");
		if (dlg.exec() != QDialog::Accepted)
			return;
		const QColor c = dlg.selectedColor();
		obs_data_t *d = obs_data_create();
		obs_data_set_int(d, "border_color", (uint32_t(c.alpha()) << 24) | (uint32_t(c.blue()) << 16) |
							    (uint32_t(c.green()) << 8) | uint32_t(c.red()));
		if (m_border->value() == 0)
			obs_data_set_double(d, "border", 8);
		setFrameSettings(d);
		obs_data_release(d);
	});
	connect(m_mask, &QPushButton::clicked, this, [this] {
		const QString f = QFileDialog::getOpenFileName(this, T("Image de masque"), QDir::homePath(),
							       T("Images (*.png *.jpg *.jpeg *.webp *.bmp)"));
		if (f.isEmpty())
			return;
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "mask_file", f.toUtf8().constData());
		obs_data_set_bool(d, "mask_alpha", f.endsWith(".png", Qt::CaseInsensitive));
		setFrameSettings(d);
		obs_data_release(d);
	});
	connect(m_maskClear, &QPushButton::clicked, this, [this] {
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "mask_file", "");
		setFrameSettings(d);
		obs_data_release(d);
	});
	connect(m_maskInvert, &QCheckBox::toggled, this, [this](bool on) {
		if (m_sync)
			return;
		obs_data_t *d = obs_data_create();
		obs_data_set_bool(d, "mask_invert", on);
		setFrameSettings(d);
		obs_data_release(d);
	});
	auto transitionChanged = [this] {
		if (m_sync || m_shot < 0)
			return;
		m_studio->setSceneTransition(m_shot, m_transition->currentData().toString(), m_transMs->value());
	};
	connect(m_transition, qOverload<int>(&QComboBox::activated), this, transitionChanged);
	connect(m_transMs, &QSpinBox::valueChanged, this, transitionChanged);
	connect(allTrans, &QPushButton::clicked, this, [this] { emit transitionsWanted(m_shot); });

	// Numbers follow the mouse while dragging.
	auto *follow = new QTimer(this);
	connect(follow, &QTimer::timeout, this, [this] {
		if (isVisible() && m_canvas->selected())
			refreshProps();
	});
	follow->start(120);

	auto *sc = new QShortcut(QKeySequence::Undo, this);
	connect(sc, &QShortcut::activated, m_canvas, &SceneCanvas::undo);
	auto *sr = new QShortcut(QKeySequence::Redo, this);
	connect(sr, &QShortcut::activated, m_canvas, &SceneCanvas::redo);

	refreshScenes();
	setShot(shot);
}

void SceneEditor::setShot(int shot)
{
	if (shot < 0 || shot >= m_studio->shots().size())
		shot = m_studio->shots().isEmpty() ? -1 : 0;
	if (shot >= 0)
		m_studio->makeFree(shot);
	m_shot = shot;
	m_canvas->setShot(shot);
	refreshScenes();
	refreshSources();
	refreshLayers();
	refreshProps();
	refreshState();
}

void SceneEditor::refreshScenes()
{
	m_sync = true;
	m_scenes->clear();
	const auto &shots = m_studio->shots();
	for (int i = 0; i < shots.size(); ++i)
		m_scenes->addItem(QString("%1  ·  %2").arg(i + 1).arg(shots[i].name), i);
	m_scenes->setCurrentIndex(m_shot);
	if (m_shot >= 0 && m_shot < shots.size()) {
		const int t = m_transition->findData(shots[m_shot].transition);
		m_transition->setCurrentIndex(t < 0 ? 0 : t);
		m_transMs->setValue(shots[m_shot].transitionMs);
	}
	m_sync = false;
}

void SceneEditor::refreshState()
{
	if (m_shot >= 0 && m_shot == m_studio->program()) {
		m_onAir->setObjectName("air");
		m_onAir->setText(T("●  À L'ANTENNE · vos changements se voient en direct"));
	} else if (m_shot >= 0 && m_shot == m_studio->preview()) {
		m_onAir->setObjectName("prev");
		m_onAir->setText(T("EN APERÇU"));
	} else {
		m_onAir->setObjectName("idle");
		m_onAir->setText(T("Hors antenne : modifiez tranquillement"));
	}
	m_onAir->style()->unpolish(m_onAir);
	m_onAir->style()->polish(m_onAir);
}

void SceneEditor::refreshSources()
{
	const QString filter = m_sourceFilter->text().trimmed();
	m_sources->clear();
	for (obs_source_t *src : m_studio->library()) {
		const QString name = QString::fromUtf8(obs_source_get_name(src));
		if (!filter.isEmpty() && !name.contains(filter, Qt::CaseInsensitive))
			continue;
		QString glyph;
		const QString kind = sourceKind(src, &glyph);
		const int used = m_studio->scenesUsing(src);
		auto *it = new QListWidgetItem(QString("%1   %2\n      %3 · %4").arg(glyph, name, kind,
								    used ? QString(T("dans %1 scène(s)")).arg(used) : T("dans aucune scène")));
		it->setData(Qt::UserRole, name);
		it->setToolTip(T("Glissez sur l'image pour l'ajouter à cet endroit"));
		m_sources->addItem(it);
	}
	if (m_sources->count() == 0)
		m_sources->addItem(new QListWidgetItem(T("Aucune source. Ajoutez une caméra, une photo, une vidéo…")));
	// The list makes the drag: put the source's name in it.
	m_sources->setDragEnabled(true);
	disconnect(m_sources, &QListWidget::itemPressed, nullptr, nullptr);
	connect(m_sources, &QListWidget::itemPressed, this, [this](QListWidgetItem *it) {
		const QString name = it->data(Qt::UserRole).toString();
		if (name.isEmpty() || !(QApplication::mouseButtons() & Qt::LeftButton))
			return;
		QTimer::singleShot(0, this, [this, name] {
			if (!(QApplication::mouseButtons() & Qt::LeftButton))
				return;
			auto *drag = new QDrag(m_sources);
			auto *mime = new QMimeData;
			mime->setData("application/x-studiospace-source", name.toUtf8());
			mime->setText(name);
			drag->setMimeData(mime);
			drag->exec(Qt::CopyAction);
		});
	});
}

void SceneEditor::refreshLayers()
{
	m_sync = true;
	m_layers->clear();
	obs_source_t *sceneSrc = m_studio->shotSource(m_shot);
	obs_scene_t *scene = sceneSrc ? obs_scene_from_source(sceneSrc) : nullptr;
	QVector<obs_sceneitem_t *> list;
	if (scene)
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *it, void *p) {
				static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(it);
				return true;
			},
			&list);
	for (int i = int(list.size()) - 1; i >= 0; --i) {
		obs_sceneitem_t *it = list[i];
		obs_source_t *src = obs_sceneitem_get_source(it);
		obs_source_t *child = frame::childOf(src);
		QString glyph;
		const QString kind = sourceKind(child, &glyph);
		QString flags;
		if (!obs_sceneitem_visible(it))
			flags += T("  · caché");
		if (obs_sceneitem_locked(it))
			flags += T("  · verrouillé");
		if (frame::isFrame(src))
			flags += T("  · cadre");
		auto *li = new QListWidgetItem(QString("%1   %2\n      %3%4").arg(glyph, QString::fromUtf8(obs_source_get_name(child)),
										kind, flags));
		li->setData(Qt::UserRole, QVariant::fromValue<void *>(it));
		if (!obs_sceneitem_visible(it))
			li->setForeground(QColor(255, 255, 255, 110));
		m_layers->addItem(li);
		if (it == m_canvas->selected())
			m_layers->setCurrentItem(li);
	}
	if (list.isEmpty())
		m_layers->addItem(new QListWidgetItem(T("Aucun élément pour l'instant")));
	m_sync = false;
}

void SceneEditor::refreshProps()
{
	obs_sceneitem_t *it = m_canvas->selected();
	m_props->setEnabled(it != nullptr);
	m_sync = true;
	if (!it) {
		m_propTitle->setText(T("CHOISISSEZ UN ÉLÉMENT SUR L'IMAGE"));
		m_sync = false;
		return;
	}
	obs_source_t *src = obs_sceneitem_get_source(it);
	m_propTitle->setText(QString::fromUtf8(obs_source_get_name(frame::childOf(src))).toUpper());
	vec2 pos, b;
	obs_sceneitem_get_pos(it, &pos);
	obs_sceneitem_get_bounds(it, &b);
	auto set = [](QDoubleSpinBox *s, double v) {
		if (!s->hasFocus())
			s->setValue(v);
	};
	set(m_x, pos.x - b.x / 2);
	set(m_y, pos.y - b.y / 2);
	set(m_w, b.x);
	set(m_h, b.y);
	set(m_rot, obs_sceneitem_get_rot(it));
	if (!m_radius->isSliderDown() && !m_border->isSliderDown() && !m_opacity->isSliderDown()) {
		obs_data_t *d = frame::isFrame(src) ? obs_source_get_settings(src) : nullptr;
		obs_data_t *def = obs_data_create();
		obs_data_set_default_double(def, "radius", 40);
		obs_data_set_default_double(def, "opacity", 1);
		obs_data_t *s = d ? d : def;
		if (!m_shape->view()->isVisible())
			m_shape->setCurrentIndex(int(obs_data_get_int(s, "shape")));
		m_radius->setValue(int(obs_data_get_double(s, "radius")));
		m_border->setValue(int(obs_data_get_double(s, "border")));
		m_opacity->setValue(int(std::lround(obs_data_get_double(s, "opacity") * 100)));
		m_maskInvert->setChecked(obs_data_get_bool(s, "mask_invert"));
		const QString mask = QString::fromUtf8(obs_data_get_string(s, "mask_file"));
		m_mask->setText(mask.isEmpty() ? T("Masque image…") : QFileInfo(mask).fileName());
		m_maskClear->setEnabled(!mask.isEmpty());
		obs_data_release(def);
		if (d)
			obs_data_release(d);
	}
	m_sync = false;
}

void SceneEditor::addSource(obs_source_t *src, const QPointF *at)
{
	if (m_shot < 0 || !src)
		return;
	m_canvas->beginEdit();
	obs_sceneitem_t *it = m_studio->addToScene(m_shot, src);
	if (it && at) {
		vec2 pos = {float(at->x()), float(at->y())};
		obs_sceneitem_set_pos(it, &pos);
	}
	m_canvas->endEdit();
	if (it)
		m_canvas->select(it);
	refreshLayers();
	refreshSources();
}

static obs_source_t *makeSource(const char *id, const QString &name, obs_data_t *settings)
{
	return obs_source_create(id, name.toUtf8().constData(), settings, nullptr);
}

QVector<obs_source_t *> SceneEditor::askPhotosOrVideos(QWidget *parent)
{
	QVector<obs_source_t *> out;
	const QStringList files = QFileDialog::getOpenFileNames(
		parent, T("Photos et vidéos"), QDir::homePath(),
		T("Photos et vidéos (*.png *.jpg *.jpeg *.webp *.gif *.bmp *.mp4 *.mov *.mkv *.webm *.m4v *.avi *.mp3 *.wav *.m4a)"));
	for (const QString &f : files) {
		const QString ext = QFileInfo(f).suffix().toLower();
		const bool image = QStringList{"png", "jpg", "jpeg", "webp", "gif", "bmp"}.contains(ext);
		obs_data_t *d = obs_data_create();
		obs_source_t *src;
		if (image) {
			obs_data_set_string(d, "file", f.toUtf8().constData());
			src = makeSource("image_source", QFileInfo(f).completeBaseName(), d);
		} else {
			obs_data_set_bool(d, "is_local_file", true);
			obs_data_set_string(d, "local_file", f.toUtf8().constData());
			obs_data_set_bool(d, "looping", true);
			obs_data_set_bool(d, "hw_decode", true);
			src = makeSource("ffmpeg_source", QFileInfo(f).completeBaseName(), d);
		}
		obs_data_release(d);
		if (src)
			out << src;
	}
	return out;
}

void SceneEditor::addPhotoOrVideo()
{
	for (obs_source_t *src : askPhotosOrVideos(this)) {
		addSource(src);
		obs_source_release(src);
	}
}

obs_source_t *SceneEditor::askLink(QWidget *parent)
{
	bool ok = false;
	const QString url = QInputDialog::getText(parent, T("Ajouter un lien"),
						  T("Adresse d'une page web, d'une vidéo (.mp4, .m3u8) ou d'un flux (rtmp, srt, rtsp) :"),
						  QLineEdit::Normal, "https://", &ok)
				    .trimmed();
	if (!ok || url.size() < 8)
		return nullptr;
	const QString low = url.toLower();
	const bool media = low.startsWith("rtmp") || low.startsWith("srt") || low.startsWith("rtsp") ||
			   low.startsWith("udp") || low.contains(".mp4") || low.contains(".m3u8") || low.contains(".mov") ||
			   low.contains(".webm") || low.contains(".mp3");
	obs_data_t *d = obs_data_create();
	obs_source_t *src = nullptr;
	const QString host = QUrl(url).host().isEmpty() ? T("Lien") : QUrl(url).host();
	if (media || !obs_source_get_display_name("browser_source")) {
		obs_data_set_bool(d, "is_local_file", false);
		obs_data_set_string(d, "input", url.toUtf8().constData());
		obs_data_set_bool(d, "hw_decode", true);
		obs_data_set_int(d, "reconnect_delay_sec", 2);
		src = makeSource("ffmpeg_source", host, d);
	} else {
		obs_data_set_string(d, "url", url.toUtf8().constData());
		obs_data_set_int(d, "width", canvasW());
		obs_data_set_int(d, "height", canvasH());
		obs_data_set_bool(d, "reroute_audio", false);
		src = makeSource("browser_source", host, d);
	}
	obs_data_release(d);
	return src;
}

void SceneEditor::addLink()
{
	if (obs_source_t *src = askLink(this)) {
		addSource(src);
		obs_source_release(src);
	}
}

obs_source_t *SceneEditor::askText(QWidget *parent)
{
	bool ok = false;
	const QString text = QInputDialog::getMultiLineText(parent, T("Ajouter un texte"), T("Texte à afficher :"),
							    T("Bienvenue sur StudioSpace"), &ok);
	if (!ok || text.trimmed().isEmpty())
		return nullptr;
	return createText(text.section('\n', 0, 0).left(24), text);
}

void SceneEditor::addText()
{
	if (obs_source_t *src = askText(this)) {
		addSource(src);
		obs_source_release(src);
	}
}

void SceneEditor::editText(obs_sceneitem_t *item)
{
	obs_source_t *src = frame::childOf(obs_sceneitem_get_source(item));
	bool ok = false;
	const QString text = QInputDialog::getMultiLineText(this, T("Modifier le texte"), T("Texte à afficher :"),
							    textOf(src), &ok);
	if (!ok || text.trimmed().isEmpty())
		return;
	setText(src, text);
}

obs_source_t *SceneEditor::askColor(QWidget *parent)
{
	QColorDialog dlg(QColor("#1A5BFF"), parent);
	dlg.setOption(QColorDialog::ShowAlphaChannel);
	dlg.setStyleSheet("QWidget { background: #0D1846; color: white; }");
	if (dlg.exec() != QDialog::Accepted)
		return nullptr;
	const QColor c = dlg.selectedColor();
	obs_data_t *d = obs_data_create();
	obs_data_set_int(d, "color", (uint32_t(c.alpha()) << 24) | (uint32_t(c.blue()) << 16) | (uint32_t(c.green()) << 8) |
					     uint32_t(c.red()));
	obs_data_set_int(d, "width", canvasW());
	obs_data_set_int(d, "height", canvasH());
	obs_source_t *src = makeSource("color_source_v3", T("Couleur ") + c.name().toUpper(), d);
	obs_data_release(d);
	return src;
}

void SceneEditor::addColor()
{
	if (obs_source_t *src = askColor(this)) {
		addSource(src);
		obs_source_release(src);
	}
}

void SceneEditor::addElement(const QString &kind)
{
	if (obs_source_t *src = ElementDialog::create(kind, this)) {
		addSource(src);
		obs_source_release(src);
	}
}

void SceneEditor::elementMenu()
{
	QMenu menu(this);
	for (const element::Kind &k : element::kinds()) {
		QAction *a = menu.addAction(k.glyph + "  " + k.label, this, [this, k] { addElement(k.id); });
		a->setToolTip(k.hint);
	}
	menu.setToolTipsVisible(true);
	menu.exec(QCursor::pos());
}

void SceneEditor::addScene()
{
	const QVector<int> ok = m_studio->nestableScenes(m_shot);
	QMenu menu(this);
	for (int i : ok)
		menu.addAction("▦  " + m_studio->shots()[i].name, this, [this, i] {
			m_canvas->beginEdit();
			obs_sceneitem_t *it = m_studio->addSceneToScene(m_shot, i);
			m_canvas->endEdit();
			if (it)
				m_canvas->select(it);
			refreshLayers();
		});
	if (ok.isEmpty())
		menu.addAction(T("Aucune autre scène. Créez-en une d'abord (« ＋ Nouvelle scène »)."))->setEnabled(false);
	menu.addSeparator();
	auto *help = menu.addAction(T("Une scène dans une autre : un même décor (logo, bandeau, fond) réutilisé partout. "
				      "Modifiez-la une fois, elle change dans toutes les scènes."));
	help->setEnabled(false);
	menu.exec(QCursor::pos());
}

void SceneEditor::addNewSource()
{
	AddSourceDialog dlg(m_studio, this);
	if (dlg.exec() == QDialog::Accepted && dlg.added() && m_studio->library().contains(dlg.added()))
		addSource(dlg.added());
}

// Frame settings ----------------------------------------------------------

static bool frameIsNeutral(obs_data_t *s)
{
	return obs_data_get_int(s, "shape") == 0 && obs_data_get_double(s, "border") <= 0.0 &&
	       obs_data_get_double(s, "opacity") >= 0.999 && !*obs_data_get_string(s, "mask_file");
}

void SceneEditor::setFrameValue(const char *key, double v)
{
	if (m_sync)
		return;
	obs_data_t *d = obs_data_create();
	if (strcmp(key, "shape") == 0)
		obs_data_set_int(d, key, int(v));
	else
		obs_data_set_double(d, key, v);
	setFrameSettings(d);
	obs_data_release(d);
}

void SceneEditor::setFrameSettings(obs_data_t *changes)
{
	obs_sceneitem_t *it = m_canvas->selected();
	if (!it || m_shot < 0)
		return;
	m_canvas->beginEdit();
	obs_source_t *src = obs_sceneitem_get_source(it);
	if (frame::isFrame(src)) {
		obs_data_t *s = obs_source_get_settings(src);
		obs_data_apply(s, changes);
		if (frameIsNeutral(s)) {
			obs_sceneitem_t *n = m_studio->replaceItemSource(m_shot, it, frame::childOf(src));
			m_canvas->select(n);
		} else
			obs_source_update(src, changes);
		obs_data_release(s);
	} else {
		obs_data_t *s = obs_data_create();
		obs_data_set_double(s, "radius", 40);
		obs_data_set_double(s, "opacity", 1);
		obs_data_set_int(s, "border_color", 0xFFFFFFFF);
		obs_data_apply(s, changes);
		if (!frameIsNeutral(s)) {
			obs_source_t *f = frame::create(src, s);
			if (f) {
				obs_sceneitem_t *n = m_studio->replaceItemSource(m_shot, it, f);
				obs_source_release(f);
				m_canvas->select(n);
			}
		}
		obs_data_release(s);
	}
	m_canvas->endEdit();
	refreshLayers();
	refreshProps();
}

// Placement shortcuts -------------------------------------------------------

void SceneEditor::applyFit(const QString &how)
{
	obs_sceneitem_t *it = m_canvas->selected();
	if (!it)
		return;
	const float W = float(canvasW()), H = float(canvasH());
	m_canvas->beginEdit();
	vec2 b, pos;
	obs_sceneitem_get_bounds(it, &b);
	obs_sceneitem_get_pos(it, &pos);
	if (how == "full") {
		b = {W, H};
		pos = {W / 2, H / 2};
		obs_sceneitem_set_rot(it, 0);
	} else if (how == "center") {
		pos = {W / 2, H / 2};
	} else if (how == "left") {
		b = {W / 2, H};
		pos = {W / 4, H / 2};
		obs_sceneitem_set_rot(it, 0);
	} else if (how == "right") {
		b = {W / 2, H};
		pos = {W * 3 / 4, H / 2};
		obs_sceneitem_set_rot(it, 0);
	} else if (how == "pip") {
		const float m = H * 0.045f;
		b = {W * 0.30f, H * 0.30f};
		pos = {W - m - b.x / 2, H - m - b.y / 2};
	} else if (how == "straight") {
		obs_sceneitem_set_rot(it, 0);
	}
	obs_sceneitem_set_bounds(it, &b);
	obs_sceneitem_set_pos(it, &pos);
	m_canvas->endEdit();
	m_canvas->update();
}

void SceneEditor::order(int how)
{
	obs_sceneitem_t *it = m_canvas->selected();
	if (!it)
		return;
	static const obs_order_movement moves[] = {OBS_ORDER_MOVE_TOP, OBS_ORDER_MOVE_UP, OBS_ORDER_MOVE_DOWN,
						   OBS_ORDER_MOVE_BOTTOM};
	m_canvas->beginEdit();
	obs_sceneitem_set_order(it, moves[how]);
	m_canvas->endEdit();
	refreshLayers();
}

void SceneEditor::removeSelected()
{
	obs_sceneitem_t *it = m_canvas->selected();
	if (!it)
		return;
	m_canvas->beginEdit();
	m_canvas->select(nullptr);
	obs_sceneitem_remove(it);
	m_canvas->endEdit();
	refreshLayers();
	refreshSources();
}

void SceneEditor::duplicateSelected()
{
	obs_sceneitem_t *it = m_canvas->selected();
	if (!it || m_shot < 0)
		return;
	// Through the scene state: the copy gets its own frame too.
	QJsonArray state = m_studio->sceneState(m_shot);
	obs_source_t *sceneSrc = m_studio->shotSource(m_shot);
	QVector<obs_sceneitem_t *> list;
	obs_scene_enum_items(
		obs_scene_from_source(sceneSrc),
		[](obs_scene_t *, obs_sceneitem_t *i, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(i);
			return true;
		},
		&list);
	const int at = int(list.indexOf(it));
	if (at < 0)
		return;
	QJsonObject copy = state[at].toObject();
	copy["x"] = copy["x"].toDouble() + 40;
	copy["y"] = copy["y"].toDouble() + 40;
	copy["locked"] = false;
	state.insert(at + 1, copy);
	m_canvas->beginEdit();
	m_studio->setSceneState(m_shot, state);
	m_canvas->endEdit();
	list.clear();
	obs_scene_enum_items(
		obs_scene_from_source(sceneSrc),
		[](obs_scene_t *, obs_sceneitem_t *i, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(i);
			return true;
		},
		&list);
	if (at + 1 < list.size())
		m_canvas->select(list[at + 1]);
}

void SceneEditor::itemMenu(obs_sceneitem_t *it, const QPoint &global)
{
	QMenu menu(this);
	if (!it) {
		menu.addAction(T("Ajouter une photo / vidéo…"), this, &SceneEditor::addPhotoOrVideo);
		menu.addAction(T("Ajouter un lien…"), this, &SceneEditor::addLink);
		menu.addAction(T("Ajouter un texte…"), this, &SceneEditor::addText);
		menu.addAction(T("Ajouter une couleur…"), this, &SceneEditor::addColor);
		menu.addAction(T("Ajouter une scène…"), this, &SceneEditor::addScene);
		QMenu *el = menu.addMenu(T("Ajouter un élément"));
		for (const element::Kind &k : element::kinds())
			el->addAction(k.glyph + "  " + k.label, this, [this, k] { addElement(k.id); });
		menu.addSeparator();
		menu.addAction(T("Filtres de la scène…"), this, [this] {
			if (obs_source_t *src = m_studio->shotSource(m_shot)) {
				FiltersDialog dlg(src, this);
				dlg.exec();
			}
		});
		menu.exec(global);
		return;
	}
	menu.addAction(T("Tout devant"), this, [this] { order(0); });
	menu.addAction(T("Monter d'un cran"), this, [this] { order(1); });
	menu.addAction(T("Descendre d'un cran"), this, [this] { order(2); });
	menu.addAction(T("Tout derrière"), this, [this] { order(3); });
	menu.addSeparator();
	menu.addAction(T("Plein écran"), this, [this] { applyFit("full"); });
	menu.addAction(T("Centrer"), this, [this] { applyFit("center"); });
	menu.addAction(T("Remettre droit"), this, [this] { applyFit("straight"); });
	menu.addAction(T("Retirer le rognage"), this, [this, it] {
		m_canvas->beginEdit();
		obs_sceneitem_crop none = {};
		obs_sceneitem_set_crop(it, &none);
		m_canvas->endEdit();
	});
	QAction *keep = menu.addAction(T("Garder les proportions"));
	keep->setCheckable(true);
	keep->setChecked(obs_sceneitem_get_bounds_type(it) != OBS_BOUNDS_STRETCH);
	connect(keep, &QAction::toggled, this, [this, it](bool on) {
		m_canvas->beginEdit();
		obs_sceneitem_set_bounds_type(it, on ? OBS_BOUNDS_SCALE_INNER : OBS_BOUNDS_STRETCH);
		m_canvas->endEdit();
	});
	menu.addSeparator();
	menu.addAction(T("Cercle"), this, [this] { setFrameValue("shape", 2); });
	menu.addAction(T("Coins arrondis"), this, [this] { setFrameValue("shape", 1); });
	menu.addAction(T("Bordure blanche"), this, [this] {
		obs_data_t *d = obs_data_create();
		obs_data_set_double(d, "border", 8);
		obs_data_set_int(d, "border_color", 0xFFFFFFFF);
		setFrameSettings(d);
		obs_data_release(d);
	});
	menu.addAction(T("Sans cadre"), this, [this] {
		obs_data_t *d = obs_data_create();
		obs_data_set_int(d, "shape", 0);
		obs_data_set_double(d, "border", 0);
		obs_data_set_double(d, "opacity", 1);
		obs_data_set_string(d, "mask_file", "");
		setFrameSettings(d);
		obs_data_release(d);
	});
	menu.addSeparator();
	obs_source_t *child = frame::childOf(obs_sceneitem_get_source(it));
	if (isTextSource(child))
		menu.addAction(T("Modifier le texte…"), this, [this, it] { editText(it); });
	if (element::isElement(child)) {
		menu.addAction(T("Modifier l'élément…"), this, [this, child] { ElementDialog::edit(child, this); });
		const QString kind = element::kindOf(child);
		if (kind == "rebours" || kind == "chrono")
			menu.addAction(T("Recommencer à zéro"), this, [child] { element::restart(child); });
		if (kind == "chrono")
			menu.addAction(T("Pause / reprendre"), this, [child] { element::togglePause(child); });
	}
	if (!obs_scene_from_source(child))
		menu.addAction(T("Filtres…"), this, [this, child] {
			FiltersDialog dlg(child, this);
			dlg.exec();
		});
	else
		menu.addAction(T("Filtres de cette scène…"), this, [this, child] {
			FiltersDialog dlg(child, this);
			dlg.exec();
		});
	menu.addAction(T("Dupliquer"), this, &SceneEditor::duplicateSelected);
	menu.addAction(obs_sceneitem_visible(it) ? T("Cacher") : T("Montrer"), this, [this, it] {
		m_canvas->beginEdit();
		obs_sceneitem_set_visible(it, !obs_sceneitem_visible(it));
		m_canvas->endEdit();
	});
	menu.addAction(obs_sceneitem_locked(it) ? T("Déverrouiller") : T("Verrouiller"), this, [this, it] {
		m_canvas->beginEdit();
		obs_sceneitem_set_locked(it, !obs_sceneitem_locked(it));
		m_canvas->endEdit();
	});
	menu.addSeparator();
	menu.addAction(T("Retirer de la scène"), this, &SceneEditor::removeSelected);
	menu.exec(global);
}

// ---------------------------------------------------------------------------
// Captures and a check of the mouse work (tests: --scenes-captures).

#include <QElapsedTimer>
#include <QMouseEvent>
#include <QWheelEvent>

static void pump(int ms)
{
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

static void mouse(QWidget *w, QEvent::Type type, QPointF at, Qt::MouseButtons buttons,
		  Qt::KeyboardModifiers mods = Qt::NoModifier)
{
	QMouseEvent e(type, at, w->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
		      mods);
	QCoreApplication::sendEvent(w, &e);
}

bool SceneEditor::captureTour(const QString &folder)
{
	QDir().mkpath(folder);
	resize(1600, 920);
	show();
	m_canvas->waitFrame(4000);
	pump(800);
	obs_source_t *sceneSrc = m_studio->shotSource(m_shot);
	QVector<obs_sceneitem_t *> list;
	obs_scene_enum_items(
		obs_scene_from_source(sceneSrc),
		[](obs_scene_t *, obs_sceneitem_t *i, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(i);
			return true;
		},
		&list);
	printf("scène « %s » : %d éléments\n", qPrintable(m_studio->shots()[m_shot].name), int(list.size()));
	if (list.size() < 2)
		return false;
	obs_sceneitem_t *it = list[list.size() >= 3 ? 2 : 1];
	m_canvas->select(it);
	pump(400);
	bool ok = grab().save(folder + "/1_composer_la_scene.png");

	// Move it with the mouse.
	auto where = [this](obs_sceneitem_t *i) {
		matrix4 m;
		obs_sceneitem_get_box_transform(i, &m);
		return QPointF(m.t.x + (m.x.x + m.y.x) / 2, m.t.y + (m.x.y + m.y.y) / 2);
	};
	auto toW = [this](QPointF c) {
		const QPointF a = m_canvas->toCanvas(QPointF(0, 0)), b = m_canvas->toCanvas(QPointF(100, 100));
		const double k = 100.0 / (b.x() - a.x());
		return QPointF((c.x() - a.x()) * k, (c.y() - a.y()) * k);
	};
	vec2 b0;
	obs_sceneitem_get_bounds(it, &b0);
	const QPointF c0 = where(it);
	QPointF w = toW(c0);
	mouse(m_canvas, QEvent::MouseButtonPress, w, Qt::LeftButton);
	for (int i = 1; i <= 10; ++i)
		mouse(m_canvas, QEvent::MouseMove, w + QPointF(-14 * i, -6 * i), Qt::LeftButton);
	pump(300);
	ok = grab().save(folder + "/2_deplacer_a_la_souris.png") && ok;
	mouse(m_canvas, QEvent::MouseButtonRelease, w + QPointF(-140, -60), Qt::NoButton);
	const QPointF c1 = where(it);
	printf("déplacer : centre %.0f,%.0f -> %.0f,%.0f\n", c0.x(), c0.y(), c1.x(), c1.y());

	// Bigger by the bottom-right corner.
	matrix4 m;
	obs_sceneitem_get_box_transform(it, &m);
	QPointF corner = toW(QPointF(m.t.x + m.x.x + m.y.x, m.t.y + m.x.y + m.y.y));
	mouse(m_canvas, QEvent::MouseButtonPress, corner, Qt::LeftButton);
	for (int i = 1; i <= 8; ++i)
		mouse(m_canvas, QEvent::MouseMove, corner + QPointF(9 * i, 6 * i), Qt::LeftButton);
	pump(300);
	ok = grab().save(folder + "/3_agrandir_par_le_coin.png") && ok;
	mouse(m_canvas, QEvent::MouseButtonRelease, corner + QPointF(72, 48), Qt::NoButton);
	vec2 b1;
	obs_sceneitem_get_bounds(it, &b1);
	printf("agrandir : %.0f×%.0f -> %.0f×%.0f\n", b0.x, b0.y, b1.x, b1.y);

	// Turn it with the round handle above.
	obs_sceneitem_get_box_transform(it, &m);
	const QPointF top = toW(QPointF(m.t.x + m.x.x / 2, m.t.y + m.x.y / 2));
	const QPointF centre = toW(where(it));
	QPointF up = top - centre;
	up /= std::hypot(up.x(), up.y());
	const QPointF handle = top + up * 34;
	mouse(m_canvas, QEvent::MouseButtonPress, handle, Qt::LeftButton);
	for (int i = 1; i <= 8; ++i)
		mouse(m_canvas, QEvent::MouseMove, handle + QPointF(10 * i, 2 * i), Qt::LeftButton);
	pump(300);
	ok = grab().save(folder + "/4_tourner.png") && ok;
	mouse(m_canvas, QEvent::MouseButtonRelease, handle + QPointF(80, 16), Qt::NoButton);
	printf("tourner : %.1f°\n", obs_sceneitem_get_rot(it));

	// Wheel = size.
	vec2 bw0;
	obs_sceneitem_get_bounds(it, &bw0);
	QWheelEvent we(toW(where(it)), m_canvas->mapToGlobal(toW(where(it))), QPoint(), QPoint(0, -240), Qt::NoButton,
		       Qt::NoModifier, Qt::NoScrollPhase, false);
	QCoreApplication::sendEvent(m_canvas, &we);
	vec2 bw1;
	obs_sceneitem_get_bounds(it, &bw1);
	printf("molette : %.0f -> %.0f px de large\n", bw0.x, bw1.x);

	// Layer order and undo.
	const QJsonArray before = m_studio->sceneState(m_shot);
	order(0);
	list.clear();
	obs_scene_enum_items(
		obs_scene_from_source(sceneSrc),
		[](obs_scene_t *, obs_sceneitem_t *i, void *p) {
			static_cast<QVector<obs_sceneitem_t *> *>(p)->push_back(i);
			return true;
		},
		&list);
	printf("tout devant : %s\n", !list.isEmpty() && list.last() == m_canvas->selected() ? "oui" : "non");
	m_canvas->undo();
	printf("annuler : %s\n", m_studio->sceneState(m_shot) == before ? "retour à l'état d'avant" : "DIFFÉRENT");
	for (int i = 0; i < 4; ++i)
		m_canvas->undo();
	// The items are rebuilt by undo: only the canvas's selection is valid now.
	if (obs_sceneitem_t *cur = m_canvas->selected())
		printf("annuler ×5 : même élément choisi, centre %.0f,%.0f (au départ 560,520)\n", where(cur).x(),
		       where(cur).y());
	else
		printf("annuler ×5 : plus rien de choisi\n");
	pump(300);
	ok = grab().save(folder + "/5_apres_annuler.png") && ok;
	return ok;
}
