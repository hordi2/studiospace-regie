#include "habillagedialog.h"
#include "i18n.h"
#include "core/broadcaster.h"
#include "core/engine.h"
#include "core/habillage.h"
#include "projection.h"
#include "theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QSlider>
#include <QFileDialog>
#include <QFileInfo>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStyle>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

static QLabel *lbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

// The program (without habillage) with the habillage painted on top, plus the
// selected graphic shown as a preview when it is not on air.
class PreviewPane : public QWidget {
public:
	PreviewPane(Habillage *h, Engine *e, QWidget *parent = nullptr) : QWidget(parent), m_h(h), m_engine(e)
	{
		setMinimumSize(560, 315);
		auto *frames = new QTimer(this);
		connect(frames, &QTimer::timeout, this, qOverload<>(&QWidget::update));
		frames->start(40);
		auto *grab = new QTimer(this);
		connect(grab, &QTimer::timeout, this, [this] { m_backdrop = m_engine->grabProgram(true); });
		grab->start(1000);
		m_backdrop = m_engine->grabProgram(true);
	}
	void setSelected(int i) { m_selected = i; }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.fillRect(rect(), QColor("#070B24"));
		const QSize canvas = m_h->canvasSize();
		QSizeF fit = QSizeF(canvas).scaled(QSizeF(size()), Qt::KeepAspectRatio);
		const QRectF r((width() - fit.width()) / 2, (height() - fit.height()) / 2, fit.width(), fit.height());
		QPainterPath clip;
		clip.addRoundedRect(r, 14, 14);
		p.setClipPath(clip);
		p.fillRect(r, Qt::black);
		if (!m_backdrop.isNull())
			p.drawImage(r, m_backdrop);
		p.translate(r.topLeft());
		const QSize sz = fit.toSize();
		m_h->paint(p, sz);
		const auto &list = m_h->graphics();
		const bool preview = m_selected >= 0 && m_selected < list.size() && !list[m_selected].onAir;
		if (preview)
			m_h->paintOne(p, sz, list[m_selected], 1);
		p.resetTransform();
		p.setClipping(false);
		// Green = preview, red = on air, as everywhere in the app.
		const QString badge = preview ? T("APERÇU") : T("PROGRAMME");
		QFont f("DM Sans");
		f.setPixelSize(12);
		f.setWeight(QFont::Bold);
		p.setFont(f);
		const double bw = QFontMetricsF(f).horizontalAdvance(badge) + 24;
		const QRectF b(r.left() + 12, r.top() + 12, bw, 24);
		p.setPen(Qt::NoPen);
		p.setBrush(preview ? QColor("#22C55E") : QColor("#FF3D57"));
		p.drawRoundedRect(b, 10, 10);
		p.setPen(preview ? QColor("#070B24") : Qt::white);
		p.drawText(b, Qt::AlignCenter, badge);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(preview ? QColor("#22C55E") : QColor("#FF3D57"), 3));
		p.drawRoundedRect(r.adjusted(1.5, 1.5, -1.5, -1.5), 14, 14);
	}

private:
	Habillage *m_h;
	Engine *m_engine;
	QImage m_backdrop;
	int m_selected = -1;
};

HabillageDialog::HabillageDialog(Habillage *h, Engine *engine, Broadcaster *b, QWidget *parent)
	: QDialog(parent), m_h(h), m_engine(engine), m_b(b)
{
	setWindowTitle(T("Studio d'habillage"));
	setAcceptDrops(true); // PNG files dropped on the studio become graphics
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#gfx { background: #0D1846; border: 2px solid transparent; border-radius: 14px; }
QFrame#gfx[selected="true"] { border-color: #1A5BFF; }
QLabel#kind { color: #7EA6FF; font-size: 10px; font-weight: 700; letter-spacing: 2px; }
QLabel#gfxTitle { font-family: "Sora"; font-size: 14px; font-weight: 600; }
QPushButton#air { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 5px 12px; font-weight: 700; font-size: 11px; }
QPushButton#air:checked { background: #FF3D57; border-color: #FF3D57; }
QPushButton#hideAll { background: transparent; border: 1px solid rgba(255,61,87,0.6); color: #FF3D57; border-radius: 15px; padding: 6px 14px; font-weight: 700; }
QPushButton#project { background: #1A5BFF; border: none; border-radius: 14px; padding: 10px 14px; font-weight: 700; }
QPushButton#remove { background: transparent; border: none; color: rgba(255,255,255,0.5); }
QPushButton#remove:hover { color: #FF3D57; }
QLineEdit, QComboBox, QPlainTextEdit { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QFrame#editor { background: #0D1846; border-radius: 16px; }
QScrollArea { background: transparent; border: none; }
QLabel#formLabel { color: #8A95C9; font-size: 12px; }
)");
	resize(1320, 780);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(lbl(T("<b>Studio</b> d'habillage"), "h1"));
	head->addStretch();
	head->addWidget(lbl(T("Bandeaux, versets, sous-titres, logo · par-dessus le programme, sans toucher à l'aperçu"),
			    "muted"));
	root->addLayout(head);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);

	// Left: the graphics.
	auto *left = new QVBoxLayout;
	left->setSpacing(10);
	auto *lh = new QHBoxLayout;
	lh->addWidget(lbl(T("GRAPHIQUES"), "eyebrow"));
	lh->addStretch();
	auto *add = new QPushButton(T("+ Ajouter"));
	add->setObjectName("pill");
	add->setCursor(Qt::PointingHandCursor);
	connect(add, &QPushButton::clicked, this, [this, add] {
		QMenu menu(this);
		for (int k : {0, 1, 2, 3, 4, 5, int(GraphicKind::Text)})
			menu.addAction(Habillage::kindLabel(GraphicKind(k)), this, [this, k] { addGraphic(k); });
		menu.addSeparator();
		menu.addAction(T("Importer vos images PNG…"), this, [this] {
			importImages(QFileDialog::getOpenFileNames(this, T("Importer vos images PNG"), QString(),
								   T("Images (*.png *.jpg *.jpeg *.webp *.svg)")));
		});
		menu.addAction(T("Plusieurs versets d'un coup…"), this, &HabillageDialog::pasteVerses);
		menu.exec(add->mapToGlobal(QPoint(0, add->height())));
	});
	lh->addWidget(add);
	left->addLayout(lh);
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *host = new QWidget;
	host->setObjectName("rowsHost");
	host->setStyleSheet("QWidget#rowsHost { background: transparent; }");
	m_rowsLayout = new QVBoxLayout(host);
	m_rowsLayout->setContentsMargins(0, 0, 6, 0);
	m_rowsLayout->setSpacing(8);
	scroll->setWidget(host);
	left->addWidget(scroll, 1);
	auto *hideAll = new QPushButton(T("Tout retirer de l'antenne"));
	hideAll->setObjectName("hideAll");
	connect(hideAll, &QPushButton::clicked, m_h, &Habillage::hideAll);
	left->addWidget(hideAll);
	auto *leftW = new QWidget;
	leftW->setLayout(left);
	leftW->setFixedWidth(330);
	cols->addWidget(leftW);

	// Middle: preview and editor.
	auto *mid = new QVBoxLayout;
	mid->setSpacing(12);
	m_preview = new PreviewPane(m_h, m_engine);
	mid->addWidget(m_preview, 3);
	auto *editor = new QFrame;
	editor->setObjectName("editor");
	auto *ev = new QVBoxLayout(editor);
	ev->setContentsMargins(18, 14, 18, 14);
	ev->setSpacing(10);
	m_editorTitle = lbl("", "eyebrow");
	ev->addWidget(m_editorTitle);
	m_editorHost = new QWidget;
	ev->addWidget(m_editorHost);
	ev->addStretch();
	mid->addWidget(editor, 2);
	cols->addLayout(mid, 1);

	// Right: projection in the room.
	auto *right = new QVBoxLayout;
	right->setSpacing(10);
	right->addWidget(lbl(T("PROJECTION EN SALLE"), "eyebrow"));
	auto *explain = lbl(T("Ouvrez un écran sur le projecteur ou la télé de la salle. Échap ou double-clic pour le "
			    "fermer."),
			    "muted");
	explain->setWordWrap(true);
	right->addWidget(explain);
	m_screens = new QComboBox;
	const auto screens = QGuiApplication::screens();
	for (int i = 0; i < screens.size(); ++i) {
		const QSize sz = screens[i]->size() * screens[i]->devicePixelRatio();
		QString name = QString(T("Écran %1 · %2×%3")).arg(i + 1).arg(sz.width()).arg(sz.height());
		if (screens[i] == QGuiApplication::primaryScreen())
			name += T(" (principal)");
		m_screens->addItem(name);
	}
	if (screens.size() > 1)
		m_screens->setCurrentIndex(screens[0] == QGuiApplication::primaryScreen() ? 1 : 0);
	right->addWidget(m_screens);
	m_fullScreen = new QCheckBox(T("Plein écran"));
	m_fullScreen->setChecked(screens.size() > 1);
	right->addWidget(m_fullScreen);
	for (ProjectionMode m : {ProjectionMode::RoomProgram, ProjectionMode::RoomVerses, ProjectionMode::SpeakerReturn}) {
		auto *btn = new QPushButton(ProjectionWindow::modeLabel(m));
		btn->setObjectName("project");
		btn->setCursor(Qt::PointingHandCursor);
		connect(btn, &QPushButton::clicked, this, [this, m] { openProjection(int(m)); });
		right->addWidget(btn);
	}
	right->addSpacing(10);
	right->addWidget(lbl(T("NOTE POUR L'ORATEUR"), "eyebrow"));
	auto *note = new QLineEdit(m_h->speakerNote());
	note->setPlaceholderText(T("ex. Encore 5 minutes"));
	connect(note, &QLineEdit::textChanged, m_h, &Habillage::setSpeakerNote);
	right->addWidget(note);
	auto *noteHelp = lbl(T("S'affiche seulement sur l'écran retour orateur, jamais à l'antenne."), "muted");
	noteHelp->setWordWrap(true);
	right->addWidget(noteHelp);
	right->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	right->addWidget(close);
	auto *rightW = new QWidget;
	rightW->setLayout(right);
	rightW->setFixedWidth(270);
	cols->addWidget(rightW);
	root->addLayout(cols, 1);

	connect(m_h, &Habillage::onAirChanged, this, &HabillageDialog::refreshRows);
	connect(m_h, &Habillage::listReplaced, this, [this] {
		rebuildRows();
		select(std::min(m_selected, int(m_h->graphics().size()) - 1));
	});
	rebuildRows();
	select(m_h->graphics().isEmpty() ? -1 : 0);
}

void HabillageDialog::rebuildRows()
{
	for (const Row &r : m_rows)
		r.frame->deleteLater();
	m_rows.clear();
	while (QLayoutItem *it = m_rowsLayout->takeAt(0))
		delete it;
	const auto &list = m_h->graphics();
	for (int i = 0; i < list.size(); ++i) {
		Row r;
		r.frame = new QFrame;
		r.frame->setObjectName("gfx");
		r.frame->setCursor(Qt::PointingHandCursor);
		auto *h = new QHBoxLayout(r.frame);
		h->setContentsMargins(14, 10, 10, 10);
		auto *texts = new QVBoxLayout;
		texts->setSpacing(2);
		r.kind = lbl("", "kind");
		r.title = lbl("", "gfxTitle");
		r.title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		r.kind->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		texts->addWidget(r.kind);
		texts->addWidget(r.title);
		h->addLayout(texts, 1);
		r.air = new QPushButton;
		r.air->setObjectName("air");
		r.air->setCheckable(true);
		r.air->setFixedWidth(104);
		r.air->setCursor(Qt::PointingHandCursor);
		connect(r.air, &QPushButton::clicked, this, [this, i] {
			m_h->toggle(i);
			select(i);
		});
		h->addWidget(r.air);
		r.frame->installEventFilter(this);
		r.frame->setProperty("row", i);
		m_rowsLayout->addWidget(r.frame);
		m_rows.append(r);
	}
	if (list.isEmpty())
		m_rowsLayout->addWidget(lbl(T("Aucun graphique. Ajoutez-en un avec « + Ajouter »."), "muted"));
	m_rowsLayout->addStretch();
	refreshRows();
}

void HabillageDialog::refreshRows()
{
	const auto &list = m_h->graphics();
	for (int i = 0; i < m_rows.size() && i < list.size(); ++i) {
		const Graphic &g = list[i];
		QString title = g.kind == GraphicKind::Subtitle || g.kind == GraphicKind::Text ? g.text.section('\n', 0, 0) : g.title;
		if (g.kind == GraphicKind::Logo)
			title = g.tag.isEmpty() ? QString(T("Logo StudioSpace")) : QFileInfo(g.tag).fileName();
		if (title.length() > 24)
			title = title.left(23) + "…";
		m_rows[i].kind->setText(Habillage::kindLabel(g.kind).toUpper());
		m_rows[i].title->setText(title.isEmpty() ? QString(T("(sans texte)")) : title);
		m_rows[i].air->setChecked(g.onAir);
		m_rows[i].air->setText(g.onAir ? T("À L'ANTENNE") : T("AFFICHER"));
		m_rows[i].frame->setProperty("selected", i == m_selected);
		m_rows[i].frame->style()->unpolish(m_rows[i].frame);
		m_rows[i].frame->style()->polish(m_rows[i].frame);
	}
}

bool HabillageDialog::eventFilter(QObject *o, QEvent *e)
{
	if (e->type() == QEvent::MouseButtonPress) {
		const QVariant row = o->property("row");
		if (row.isValid()) {
			select(row.toInt());
			return true;
		}
	}
	return QDialog::eventFilter(o, e);
}

void HabillageDialog::select(int i)
{
	m_selected = i;
	m_preview->setSelected(i);
	refreshRows();
	buildEditor();
}

void HabillageDialog::buildEditor()
{
	delete m_editorHost->layout();
	for (QObject *c : m_editorHost->children())
		if (c->isWidgetType())
			delete c;
	auto *outer = new QVBoxLayout(m_editorHost);
	outer->setContentsMargins(0, 0, 0, 0);
	const auto &list = m_h->graphics();
	if (m_selected < 0 || m_selected >= list.size()) {
		m_editorTitle->setText(T("MODIFIER"));
		outer->addWidget(lbl(T("Choisissez un graphique à gauche pour le modifier."), "muted"));
		return;
	}
	const Graphic g = list[m_selected];
	m_editorTitle->setText(T("MODIFIER · ") + Habillage::kindLabel(g.kind).toUpper());
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(14);
	form->setVerticalSpacing(8);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	outer->addLayout(form);
	const int idx = m_selected;

	auto apply = [this, idx](auto set) {
		if (idx >= m_h->graphics().size())
			return;
		Graphic cur = m_h->graphics()[idx];
		set(cur);
		m_h->update(idx, cur);
		refreshRows();
	};
	auto line = [&](const QString &label, const QString &value, const QString &placeholder, auto set) {
		auto *e = new QLineEdit(value);
		e->setPlaceholderText(placeholder);
		connect(e, &QLineEdit::textChanged, this, [apply, set](const QString &t) { apply([&](Graphic &c) { set(c, t); }); });
		form->addRow(lbl(label, "formLabel"), e);
		return e;
	};
	auto multi = [&](const QString &label, const QString &value, const QString &placeholder, auto set) {
		auto *e = new QPlainTextEdit(value);
		e->setPlaceholderText(placeholder);
		e->setFixedHeight(84);
		connect(e, &QPlainTextEdit::textChanged, this, [apply, set, e] {
			const QString t = e->toPlainText();
			apply([&](Graphic &c) { set(c, t); });
		});
		form->addRow(lbl(label, "formLabel"), e);
		return e;
	};
	auto setTitle = [](Graphic &c, const QString &t) { c.title = t; };
	auto setText = [](Graphic &c, const QString &t) { c.text = t; };
	auto setTag = [](Graphic &c, const QString &t) { c.tag = t; };

	switch (g.kind) {
	case GraphicKind::NameBar:
		line(T("Nom"), g.title, T("ex. Grâce Mukendi"), setTitle);
		line(T("Fonction"), g.text, T("ex. Animatrice · StudioSpace"), setText);
		line(T("Étiquette"), g.tag, T("ex. Invitée (vide = aucune)"), setTag);
		break;
	case GraphicKind::Verse:
		line(T("Référence"), g.title, T("ex. Jean 3:16"), setTitle);
		multi(T("Texte"), g.text, T("Le texte du verset"), setText);
		line(T("Étiquette"), g.tag, T("ex. Verset du jour"), setTag);
		break;
	case GraphicKind::Subtitle: {
		multi(T("Texte"), g.text, T("Tapez la phrase : elle change à l'antenne en direct"), setText);
		auto *lang = new QComboBox;
		lang->setEditable(true);
		lang->addItems({T("FR"), T("EN"), T("ES"), T("LN")});
		lang->setCurrentText(g.tag);
		connect(lang, &QComboBox::currentTextChanged, this,
			[apply](const QString &t) { apply([&](Graphic &c) { c.tag = t; }); });
		form->addRow(lbl(T("Langue"), "formLabel"), lang);
		auto *help = lbl(T("La transcription automatique dans toutes les langues arrivera avec l'IA."), "muted");
		help->setWordWrap(true);
		form->addRow(QString(), help);
		break;
	}
	case GraphicKind::Logo: {
		auto *row = new QHBoxLayout;
		auto *name = lbl(g.tag.isEmpty() ? QString(T("Logo StudioSpace")) : g.tag, "muted");
		auto *pick = new QPushButton(T("Choisir une image…"));
		pick->setObjectName("pill");
		auto *reset = new QPushButton(T("Logo StudioSpace"));
		reset->setObjectName("pill");
		connect(pick, &QPushButton::clicked, this, [this, apply, name] {
			const QString f = QFileDialog::getOpenFileName(this, T("Logo"), QString(),
								       T("Images (*.png *.jpg *.jpeg *.webp *.svg)"));
			if (f.isEmpty())
				return;
			const QString copy = Habillage::importImage(f);
			name->setText(QFileInfo(f).fileName());
			apply([&](Graphic &c) { c.tag = copy; });
		});
		connect(reset, &QPushButton::clicked, this, [apply, name] {
			name->setText(T("Logo StudioSpace"));
			apply([&](Graphic &c) { c.tag.clear(); });
		});
		row->addWidget(pick);
		row->addWidget(reset);
		row->addStretch();
		form->addRow(lbl(T("Image"), "formLabel"), row);
		form->addRow(QString(), name);
		auto *help = lbl(T("PNG transparent conseillé. Il se place en haut à droite."), "muted");
		form->addRow(QString(), help);
		break;
	}
	case GraphicKind::Image: {
		line(T("Nom"), g.title, T("ex. Cadre du culte"), setTitle);
		auto *row = new QHBoxLayout;
		auto *name = lbl(g.tag.isEmpty() ? T("Aucune image") : QFileInfo(g.tag).fileName(), "muted");
		name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		auto *pick = new QPushButton(T("Changer l'image…"));
		pick->setObjectName("pill");
		connect(pick, &QPushButton::clicked, this, [this, apply, name] {
			const QString f = QFileDialog::getOpenFileName(this, T("Image"), QString(),
								       T("Images (*.png *.jpg *.jpeg *.webp *.svg)"));
			if (f.isEmpty())
				return;
			const QString copy = Habillage::importImage(f);
			name->setText(QFileInfo(f).fileName());
			apply([&](Graphic &c) { c.tag = copy; });
		});
		row->setSpacing(12);
		row->addWidget(pick);
		row->addWidget(name, 1);
		form->addRow(lbl(T("Image"), "formLabel"), row);

		auto *place = new QComboBox;
		for (const QString &id : Habillage::placeIds())
			place->addItem(Habillage::placeLabel(id), id);
		place->setCurrentIndex(std::max(0, place->findData(g.place)));
		form->addRow(lbl(T("Position"), "formLabel"), place);

		auto *sizeRow = new QHBoxLayout;
		auto *size = new QSlider(Qt::Horizontal);
		size->setRange(5, 100);
		size->setValue(g.size);
		auto *sizeLabel = lbl(QString("%1 %").arg(g.size), "muted");
		sizeLabel->setFixedWidth(48);
		sizeRow->addWidget(size, 1);
		sizeRow->addWidget(sizeLabel);
		form->addRow(lbl(T("Taille"), "formLabel"), sizeRow);
		size->setEnabled(g.place != "plein");
		connect(place, &QComboBox::currentIndexChanged, this, [apply, place, size](int) {
			const QString id = place->currentData().toString();
			size->setEnabled(id != "plein");
			apply([&](Graphic &c) { c.place = id; });
		});
		connect(size, &QSlider::valueChanged, this, [apply, sizeLabel](int v) {
			sizeLabel->setText(QString("%1 %").arg(v));
			apply([&](Graphic &c) { c.size = v; });
		});
		auto *help = lbl(T("PNG transparent conseillé. Pour un habillage plein écran, préparez l'image au format du "
				   "programme (1920×1080). Plusieurs images peuvent être à l'antenne en même temps."),
				 "muted");
		help->setWordWrap(true);
		form->addRow(QString(), help);
		break;
	}
	case GraphicKind::Text: {
		multi(T("Texte"), g.text, T("Le texte à afficher (Entrée pour aller à la ligne)"), setText);
		auto *place = new QComboBox;
		for (const QString &id : Habillage::placeIds())
			if (id != "plein")
				place->addItem(Habillage::placeLabel(id), id);
		place->setCurrentIndex(std::max(0, place->findData(g.place)));
		form->addRow(lbl(T("Position"), "formLabel"), place);
		connect(place, &QComboBox::currentIndexChanged, this, [apply, place](int) {
			const QString id = place->currentData().toString();
			apply([&](Graphic &c) { c.place = id; });
		});
		auto *sizeRow = new QHBoxLayout;
		auto *size = new QSlider(Qt::Horizontal);
		size->setRange(20, 160);
		size->setValue(std::clamp(g.size, 20, 160));
		auto *sizeLabel = lbl(QString::number(size->value()), "muted");
		sizeLabel->setFixedWidth(48);
		sizeRow->addWidget(size, 1);
		sizeRow->addWidget(sizeLabel);
		form->addRow(lbl(T("Taille du texte"), "formLabel"), sizeRow);
		connect(size, &QSlider::valueChanged, this, [apply, sizeLabel](int v) {
			sizeLabel->setText(QString::number(v));
			apply([&](Graphic &c) { c.size = v; });
		});
		auto *style = new QComboBox;
		style->addItem(T("Sur un fond bleu nuit"), QString());
		style->addItem(T("Texte seul, avec ombre"), QString("sans"));
		style->setCurrentIndex(g.tag == "sans" ? 1 : 0);
		form->addRow(lbl(T("Style"), "formLabel"), style);
		connect(style, &QComboBox::currentIndexChanged, this, [apply, style](int) {
			const QString v = style->currentData().toString();
			apply([&](Graphic &c) { c.tag = v; });
		});
		auto *help = lbl(T("Plusieurs textes peuvent être à l'antenne en même temps."), "muted");
		help->setWordWrap(true);
		form->addRow(QString(), help);
		break;
	}
	case GraphicKind::LiveTag:
		line(T("Texte"), g.title, T("ex. En direct"), setTitle);
		break;
	case GraphicKind::Ticker:
		line(T("Étiquette"), g.title, T("ex. Info"), setTitle);
		multi(T("Texte défilant"), g.text, T("Le message qui défile en bas de l'image"), setText);
		break;
	}

	auto *actions = new QHBoxLayout;
	actions->addStretch();
	auto *remove = new QPushButton(T("Supprimer ce graphique"));
	remove->setObjectName("remove");
	connect(remove, &QPushButton::clicked, this, [this, idx] {
		QTimer::singleShot(0, this, [this, idx] {
			m_h->remove(idx);
			rebuildRows();
			select(std::min(idx, int(m_h->graphics().size()) - 1));
		});
	});
	actions->addWidget(remove);
	outer->addLayout(actions);
}

void HabillageDialog::addGraphic(int kind)
{
	const int i = m_h->add(Habillage::example(GraphicKind(kind)));
	rebuildRows();
	select(i);
}

void HabillageDialog::importImages(const QStringList &files)
{
	int last = -1;
	for (const QString &f : files) {
		if (QImage(f).isNull())
			continue;
		Graphic g = Habillage::example(GraphicKind::Image);
		g.title = QFileInfo(f).completeBaseName();
		g.tag = Habillage::importImage(f);
		// A picture the size of the program is a full-screen habillage; a
		// smaller one starts in the top-left corner.
		const QImage img(g.tag);
		const QSize canvas = m_h->canvasSize();
		if (img.width() < canvas.width() * 0.6) {
			g.place = "hg";
			g.size = std::clamp(int(100.0 * img.width() / std::max(1, canvas.width())), 5, 60);
		}
		last = m_h->add(g);
	}
	if (last < 0)
		return;
	rebuildRows();
	select(last);
}

void HabillageDialog::dragEnterEvent(QDragEnterEvent *e)
{
	if (e->mimeData()->hasUrls())
		e->acceptProposedAction();
}

void HabillageDialog::dropEvent(QDropEvent *e)
{
	QStringList files;
	for (const QUrl &u : e->mimeData()->urls())
		if (u.isLocalFile())
			files << u.toLocalFile();
	importImages(files);
}

void HabillageDialog::pasteVerses()
{
	bool ok = false;
	const QString text = QInputDialog::getMultiLineText(
		this, T("Plusieurs versets"),
		T("Collez les versets, séparés par une ligne vide.\nPremière ligne = la référence, puis le texte."),
		T("Psaume 23:1\nL'Éternel est mon berger : je ne manquerai de rien.\n\nJean 14:6\nJésus lui dit : Je "
		"suis le chemin, la vérité, et la vie."),
		&ok);
	if (!ok)
		return;
	int first = -1;
	const QStringList blocks = text.split(QRegularExpression("\\n\\s*\\n"), Qt::SkipEmptyParts);
	for (const QString &block : blocks) {
		QStringList lines = block.trimmed().split('\n');
		if (lines.isEmpty())
			continue;
		Graphic g;
		g.kind = GraphicKind::Verse;
		g.title = lines.takeFirst().trimmed();
		g.text = lines.join(' ').simplified();
		const int i = m_h->add(g);
		if (first < 0)
			first = i;
	}
	rebuildRows();
	if (first >= 0)
		select(first);
}

void HabillageDialog::openProjection(int mode)
{
	const auto screens = QGuiApplication::screens();
	QScreen *screen = screens.value(m_screens->currentIndex(), QGuiApplication::primaryScreen());
	// Owned by the régie window so it stays open after this dialog closes.
	new ProjectionWindow(ProjectionMode(mode), m_h, m_b, screen, m_fullScreen->isChecked(), parentWidget());
}
