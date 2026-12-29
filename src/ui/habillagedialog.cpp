#include "habillagedialog.h"
#include "i18n.h"
#include "core/broadcaster.h"
#include "core/engine.h"
#include "core/habillage.h"
#include "core/habillagestyles.h"
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QListWidget>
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
#include <QGridLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSpinBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QIcon>
#include <QPixmap>
#include <QAbstractSpinBox>
#include <QCoreApplication>
#include <QTimer>
#include <QVBoxLayout>
#include <QColorDialog>
#include <QFontDatabase>
#include <QSpinBox>
#include <functional>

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
		// The programme behind the graphics, read back at the size of the pane
		// (not the full 4K picture: reading that back stalled the engine and
		// every screen of the régie once a second).
		auto *grab = new QTimer(this);
		connect(grab, &QTimer::timeout, this, [this] { grabBackdrop(); });
		grab->start(500);
		grabBackdrop();
	}
	void grabBackdrop()
	{
		if (!isVisible() && !m_backdrop.isNull())
			return;
		const QSize canvas = m_h->canvasSize();
		const QSize want = QSize(960, 540).boundedTo(canvas);
		const QSize fit = canvas.scaled(want, Qt::KeepAspectRatio);
		m_backdrop = m_engine->grabProgram(true, uint32_t(std::max(2, fit.width())), uint32_t(std::max(2, fit.height())));
	}
	void setSelected(int i)
	{
		m_selected = i;
		m_replay.invalidate();
	}
	// Plays the selected graphic's entrance, holds it, then its exit.
	void replay() { m_replay.start(); }
	// Dragging the graphic in the preview moves it; the wheel makes it bigger
	// or smaller, Shift + wheel turns it. Moves are in pixels of a 1080 picture.
	std::function<void(double dx, double dy, double zoom, double turn, bool done)> onAdjust;

protected:
	void mousePressEvent(QMouseEvent *e) override
	{
		m_drag = e->position();
		m_dragging = m_selected >= 0;
		if (m_dragging)
			setCursor(Qt::ClosedHandCursor);
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (!m_dragging || !onAdjust || m_view.isEmpty())
			return;
		const double k = 1080.0 / std::min(m_view.width(), m_view.height());
		const QPointF d = (e->position() - m_drag) * k;
		m_drag = e->position();
		onAdjust(d.x(), d.y(), 0, 0, false);
	}
	void mouseReleaseEvent(QMouseEvent *) override
	{
		if (m_dragging && onAdjust)
			onAdjust(0, 0, 0, 0, true);
		m_dragging = false;
		unsetCursor();
	}
	void wheelEvent(QWheelEvent *e) override
	{
		if (m_selected < 0 || !onAdjust)
			return;
		// Shift + wheel often arrives as a sideways scroll (Mac, Linux).
		const QPoint a = e->angleDelta();
		const double steps = (a.y() != 0 ? a.y() : a.x()) / 120.0;
		if (e->modifiers() & Qt::ShiftModifier)
			onAdjust(0, 0, 0, steps * 2, true);
		else
			onAdjust(0, 0, steps * 5, 0, true);
		e->accept();
	}

	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.fillRect(rect(), QColor("#070B24"));
		const QSize canvas = m_h->canvasSize();
		QSizeF fit = QSizeF(canvas).scaled(QSizeF(size()), Qt::KeepAspectRatio);
		const QRectF r((width() - fit.width()) / 2, (height() - fit.height()) / 2, fit.width(), fit.height());
		m_view = r;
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
		if (preview) {
			Graphic g = list[m_selected];
			float a = 1;
			if (m_replay.isValid()) {
				const double in = Habillage::animMsFor(g, true), out = Habillage::animMsFor(g, false);
				const double t = double(m_replay.elapsed());
				if (t < in) {
					g.onAir = true;
					a = float(t / in);
				} else if (t < in + 1200) {
					a = 1;
				} else if (t < in + 1200 + out) {
					a = float(1 - (t - in - 1200) / out);
				} else if (t < in + 1700 + out) {
					a = 0;
				} else {
					m_replay.invalidate();
				}
			}
			if (a > 0)
				m_h->paintOne(p, sz, g, a);
		}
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
	QElapsedTimer m_replay;
	QRectF m_view;
	QPointF m_drag;
	bool m_dragging = false;
};

// The ready-made graphics, as thumbnails over the programme: pick some and add them.
class LibraryDialog : public QDialog {
public:
	LibraryDialog(Habillage *h, const QImage &backdrop, QWidget *parent) : QDialog(parent), m_h(h), m_backdrop(backdrop)
	{
		setWindowTitle(T("Bibliothèque de graphiques"));
		setStyleSheet(parent ? parent->styleSheet() + R"(
QListWidget { background: #070B24; border: none; }
QListWidget::item { color: white; border-radius: 12px; padding: 6px; }
QListWidget::item:selected { background: #1A5BFF; }
QPushButton#group { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 6px 14px; font-weight: 700; }
QPushButton#group:checked { background: #1A5BFF; border-color: #1A5BFF; }
)" : QString());
		resize(1180, 760);
		auto *root = new QVBoxLayout(this);
		root->setContentsMargins(22, 18, 22, 18);
		root->setSpacing(12);
		root->addWidget(lbl(T("<b>Bibliothèque</b> · 50 graphiques prêts à l'emploi"), "h1"));
		auto *groups = new QHBoxLayout;
		const QList<QPair<QString, QString>> g = {{"", T("Tout")},
							  {"logo", T("Logos (10)")},
							  {"nom", T("Noms (5)")},
							  {"defilant", T("Bandeaux défilants (15)")},
							  {"verset", T("Versets (20)")}};
		for (const auto &gr : g) {
			auto *b = new QPushButton(gr.second);
			b->setObjectName("group");
			b->setCheckable(true);
			b->setAutoExclusive(true);
			b->setChecked(gr.first.isEmpty());
			b->setCursor(Qt::PointingHandCursor);
			connect(b, &QPushButton::clicked, this, [this, id = gr.first] { filter(id); });
			groups->addWidget(b);
		}
		groups->addStretch();
		root->addLayout(groups);
		m_list = new QListWidget;
		m_list->setViewMode(QListView::IconMode);
		m_list->setIconSize(QSize(320, 180));
		m_list->setGridSize(QSize(344, 232));
		m_list->setResizeMode(QListView::Adjust);
		m_list->setMovement(QListView::Static);
		m_list->setWordWrap(true);
		m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
		const auto &lib = hstyle::library();
		for (int i = 0; i < lib.size(); ++i) {
			auto *it = new QListWidgetItem(QIcon(thumbnail(lib[i].g)), lib[i].label);
			it->setData(Qt::UserRole, i);
			it->setData(Qt::UserRole + 1, lib[i].group);
			m_list->addItem(it);
		}
		connect(m_list, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
		root->addWidget(m_list, 1);
		auto *help = lbl(T("Double-cliquez, ou choisissez-en plusieurs (Ctrl ou Maj) puis « Ajouter ». Tout se modifie "
				   "ensuite : textes, modèle, entrée et sortie."),
				 "muted");
		help->setWordWrap(true);
		root->addWidget(help);
		auto *box = new QDialogButtonBox;
		auto *ok = box->addButton(T("Ajouter"), QDialogButtonBox::AcceptRole);
		ok->setObjectName("project");
		box->addButton(T("Annuler"), QDialogButtonBox::RejectRole)->setObjectName("pill");
		connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
		root->addWidget(box);
	}

	QVector<int> chosen() const
	{
		QVector<int> out;
		for (QListWidgetItem *it : m_list->selectedItems())
			out << it->data(Qt::UserRole).toInt();
		std::sort(out.begin(), out.end());
		return out;
	}

private:
	void filter(const QString &group)
	{
		for (int i = 0; i < m_list->count(); ++i) {
			QListWidgetItem *it = m_list->item(i);
			it->setHidden(!group.isEmpty() && it->data(Qt::UserRole + 1).toString() != group);
		}
	}

	QPixmap thumbnail(const Graphic &g) const
	{
		const QSize canvas = m_h->canvasSize();
		QImage img(canvas, QImage::Format_ARGB32_Premultiplied);
		{
			QPainter p(&img);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			if (m_backdrop.isNull()) {
				QLinearGradient grad(0, 0, canvas.width(), canvas.height());
				grad.setColorAt(0, QColor("#1B2550"));
				grad.setColorAt(1, QColor("#05081C"));
				p.fillRect(img.rect(), grad);
			} else {
				p.drawImage(QRect(QPoint(), canvas), m_backdrop);
			}
			Graphic shown = g;
			shown.onAir = true;
			m_h->paintOne(p, canvas, shown, 1);
		}
		return QPixmap::fromImage(img.scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation));
	}

	Habillage *m_h;
	QImage m_backdrop;
	QListWidget *m_list;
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
QLineEdit, QComboBox, QPlainTextEdit, QSpinBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QComboBox QAbstractItemView { background: #0B1238; color: white; selection-background-color: #1E5BFF; selection-color: white; border: 1px solid rgba(126,166,255,0.45); outline: 0; padding: 4px; }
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
		menu.addAction(T("Bibliothèque : 50 graphiques prêts…"), this, &HabillageDialog::openLibrary);
		QMenu *mine = menu.addMenu(T("Mes modèles"));
		const auto templates = Habillage::myTemplates();
		if (templates.isEmpty())
			mine->addAction(T("Aucun pour l'instant : « Enregistrer comme modèle » sous un graphique"))->setEnabled(false);
		for (const auto &t : templates) {
			const Graphic g = t.second;
			mine->addAction(t.first + "  ·  " + Habillage::kindLabel(g.kind), this, [this, g] {
				const int i = m_h->add(g);
				rebuildRows();
				select(i);
			});
		}
		if (!templates.isEmpty()) {
			QMenu *del = mine->addMenu(T("Supprimer un modèle"));
			for (const auto &t : templates) {
				const QString name = t.first;
				del->addAction(name, this, [name] { Habillage::removeTemplate(name); });
			}
		}
		menu.addAction(T("Importer vos bannières (images ou vidéos)…"), this, [this] {
			importImages(QFileDialog::getOpenFileNames(
				this, T("Importer vos bannières"), QString(),
				T("Images et vidéos (*.png *.jpg *.jpeg *.webp *.svg *.mp4 *.mov *.m4v *.webm)")));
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
	m_preview->onAdjust = [this](double dx, double dy, double zoom, double turn, bool done) {
		if (m_selected < 0 || m_selected >= m_h->graphics().size())
			return;
		Graphic c = m_h->graphics()[m_selected];
		c.perso.dx = std::clamp(int(std::lround(c.perso.dx + dx)), -1920, 1920);
		c.perso.dy = std::clamp(int(std::lround(c.perso.dy + dy)), -1080, 1080);
		c.perso.echelle = std::clamp(int(std::lround(c.perso.echelle + zoom)), 30, 250);
		c.perso.angle = std::clamp(int(std::lround(c.perso.angle + turn)), -45, 45);
		m_h->update(m_selected, c);
		if (done) // the sliders follow
			QTimer::singleShot(0, this, [this] { buildEditor(); });
	};
	mid->addWidget(m_preview, 5);
	auto *editor = new QFrame;
	editor->setObjectName("editor");
	auto *ev = new QVBoxLayout(editor);
	ev->setContentsMargins(18, 14, 18, 14);
	ev->setSpacing(10);
	m_editorTitle = lbl("", "eyebrow");
	ev->addWidget(m_editorTitle);
	m_editorHost = new QWidget;
	m_editorHost->setObjectName("editorHost");
	m_editorHost->setStyleSheet("QWidget#editorHost { background: transparent; }");
	auto *editorScroll = new QScrollArea; // the settings can be long
	m_editorScroll = editorScroll;
	editorScroll->setWidgetResizable(true);
	editorScroll->setFrameShape(QFrame::NoFrame);
	editorScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	editorScroll->viewport()->setAutoFillBackground(false);
	editorScroll->setWidget(m_editorHost);
	ev->addWidget(editorScroll, 1);
	mid->addWidget(editor, 4);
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
	right->addSpacing(6);
	right->addWidget(lbl(T("MODÈLE DE L'ÉCRAN VERSETS"), "eyebrow"));
	auto *screenLook = new QComboBox;
	for (const hstyle::Choice &c : hstyle::screenLooks())
		screenLook->addItem(c.label, c.id);
	screenLook->setCurrentIndex(std::max(0, screenLook->findData(m_h->screenLook())));
	connect(screenLook, &QComboBox::currentIndexChanged, this,
		[this, screenLook](int) { m_h->setScreenLook(screenLook->currentData().toString()); });
	right->addWidget(screenLook);
	right->addWidget(lbl(T("MODÈLE DU RETOUR ORATEUR"), "eyebrow"));
	auto *returnLook = new QComboBox;
	for (const hstyle::Choice &c : hstyle::returnLooks())
		returnLook->addItem(c.label, c.id);
	returnLook->setCurrentIndex(std::max(0, returnLook->findData(m_h->returnLook())));
	connect(returnLook, &QComboBox::currentIndexChanged, this,
		[this, returnLook](int) { m_h->setReturnLook(returnLook->currentData().toString()); });
	right->addWidget(returnLook);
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
	// In the editor, the wheel scrolls the settings; it changes a list or a
	// slider only once that control has been clicked.
	if (e->type() == QEvent::Wheel && o->property("wheelGuard").toBool() && m_editorScroll) {
		auto *w = qobject_cast<QWidget *>(o);
		if (w && !w->hasFocus()) {
			QCoreApplication::sendEvent(m_editorScroll->verticalScrollBar(), e);
			return true;
		}
	}
	if (e->type() == QEvent::MouseButtonPress) {
		const QVariant row = o->property("row");
		if (row.isValid()) {
			select(row.toInt());
			return true;
		}
	}
	return QDialog::eventFilter(o, e);
}

bool HabillageDialog::captureEditor(int i, const QString &file)
{
	resize(1500, 900);
	show();
	select(i);
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < 700)
		QCoreApplication::processEvents();
	for (QLabel *l : m_editorHost->findChildren<QLabel *>())
		if (l->text() == T("Taille du texte"))
			m_editorScroll->ensureWidgetVisible(l, 40, 260);
	t.restart();
	while (t.elapsed() < 400)
		QCoreApplication::processEvents();
	return grab().save(file);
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
	QTimer::singleShot(0, this, [this] {
		const auto widgets = m_editorHost->findChildren<QWidget *>();
		for (QWidget *w : widgets)
			if (qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSpinBox *>(w) ||
			    qobject_cast<QAbstractSlider *>(w)) {
				w->setFocusPolicy(Qt::StrongFocus);
				w->setProperty("wheelGuard", true);
				if (auto *cb = qobject_cast<QComboBox *>(w)) { // long names must not widen the panel
					cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
					cb->setMinimumContentsLength(10);
				}
				w->installEventFilter(this);
			}
	});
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
		auto *help = lbl(T("PNG transparent conseillé. Sa place et son fond se choisissent dans « Modèle »."), "muted");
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
			const QString f = QFileDialog::getOpenFileName(
				this, T("Image"), QString(), T("Images et vidéos (*.png *.jpg *.jpeg *.webp *.svg *.mp4 *.mov *.m4v *.webm)"));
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

	// Ready-made look, and how it comes in and goes out.
	QVector<hstyle::Choice> looks;
	if (g.kind == GraphicKind::Verse)
		looks = hstyle::verseLooks();
	else if (g.kind == GraphicKind::NameBar)
		looks = hstyle::nameStyles();
	else if (g.kind == GraphicKind::Logo)
		looks = hstyle::logoStyles();
	else if (g.kind == GraphicKind::Ticker)
		looks = hstyle::tickerStyles();
	if (!looks.isEmpty()) {
		auto *look = new QComboBox;
		for (const hstyle::Choice &c : looks)
			look->addItem(c.label, c.id);
		look->setCurrentIndex(std::max(0, look->findData(g.style)));
		connect(look, &QComboBox::currentIndexChanged, this, [apply, look](int) {
			const QString id = look->currentData().toString();
			apply([&](Graphic &c) { c.style = id; });
		});
		form->addRow(lbl(T("Modèle"), "formLabel"), look);
	}
	if (g.kind == GraphicKind::Verse || g.kind == GraphicKind::NameBar) {
		auto animCombo = [&](const QString &value) {
			auto *c = new QComboBox;
			c->addItem(T("Classique"), QString());
			for (const hstyle::Anim &a : hstyle::animations())
				c->addItem(a.label, a.id);
			c->setCurrentIndex(std::max(0, c->findData(value)));
			c->setMaxVisibleItems(16);
			return c;
		};
		auto *row = new QHBoxLayout;
		auto *in = animCombo(g.animIn), *out = animCombo(g.animOut);
		auto *play = new QPushButton(T("▶ Revoir"));
		play->setObjectName("pill");
		play->setToolTip(T("Rejoue l'entrée et la sortie dans l'aperçu (si le graphique n'est pas à l'antenne)"));
		row->addWidget(lbl(T("Entrée"), "formLabel"));
		row->addWidget(in, 1);
		row->addWidget(lbl(T("Sortie"), "formLabel"));
		row->addWidget(out, 1);
		row->addWidget(play);
		form->addRow(lbl(T("Animation"), "formLabel"), row);
		connect(in, &QComboBox::currentIndexChanged, this, [this, apply, in](int) {
			const QString id = in->currentData().toString();
			apply([&](Graphic &c) { c.animIn = id; });
			m_preview->replay();
		});
		connect(out, &QComboBox::currentIndexChanged, this, [this, apply, out](int) {
			const QString id = out->currentData().toString();
			apply([&](Graphic &c) { c.animOut = id; });
			m_preview->replay();
		});
		connect(play, &QPushButton::clicked, this, [this] { m_preview->replay(); });

		// The text's own entrance and exit (20 of each).
		auto textCombo = [&](const QString &value) {
			auto *c = new QComboBox;
			for (const hdraw::TextAnim &a : hdraw::textAnimations())
				c->addItem(a.label, a.id);
			c->setCurrentIndex(std::max(0, c->findData(value)));
			c->setMaxVisibleItems(21);
			return c;
		};
		auto *trow = new QHBoxLayout;
		auto *tin = textCombo(g.textIn), *tout = textCombo(g.textOut);
		trow->addWidget(lbl(T("Entrée"), "formLabel"));
		trow->addWidget(tin, 1);
		trow->addWidget(lbl(T("Sortie"), "formLabel"));
		trow->addWidget(tout, 1);
		form->addRow(lbl(T("Texte"), "formLabel"), trow);
		connect(tin, &QComboBox::currentIndexChanged, this, [this, apply, tin](int) {
			const QString id = tin->currentData().toString();
			apply([&](Graphic &c) { c.textIn = id; });
			m_preview->replay();
		});
		connect(tout, &QComboBox::currentIndexChanged, this, [this, apply, tout](int) {
			const QString id = tout->currentData().toString();
			apply([&](Graphic &c) { c.textOut = id; });
			m_preview->replay();
		});
	}

	// Place, size and angle: sliders, or drag it in the preview (wheel =
	// size, Shift + wheel = angle).
	{
		auto slider = [&](const QString &label, int lo, int hi, int value, const QString &unit, auto set) {
			auto *row = new QHBoxLayout;
			auto *sl = new QSlider(Qt::Horizontal);
			sl->setRange(lo, hi);
			sl->setValue(value);
			auto *val = lbl(QString::number(value) + unit, "muted");
			val->setFixedWidth(56);
			row->addWidget(sl, 1);
			row->addWidget(val);
			form->addRow(lbl(label, "formLabel"), row);
			connect(sl, &QSlider::valueChanged, this, [apply, set, val, unit](int v) {
				val->setText(QString::number(v) + unit);
				apply([&](Graphic &c) { set(c, v); });
			});
		};
		auto *how = lbl(T("Position et taille : glissez le graphique dans l'aperçu, molette = taille, "
				  "Maj + molette = rotation."),
				"muted");
		how->setWordWrap(true);
		form->addRow(QString(), how);
		slider(T("Gauche / droite"), -960, 960, g.perso.dx, " px", [](Graphic &c, int v) { c.perso.dx = v; });
		slider(T("Haut / bas"), -540, 540, g.perso.dy, " px", [](Graphic &c, int v) { c.perso.dy = v; });
		slider(T("Taille"), 30, 250, g.perso.echelle, " %", [](Graphic &c, int v) { c.perso.echelle = v; });
		slider(T("Rotation"), -45, 45, g.perso.angle, "°", [](Graphic &c, int v) { c.perso.angle = v; });
		auto *resetPos = new QPushButton(T("Rétablir la place d'origine"));
		resetPos->setObjectName("pill");
		connect(resetPos, &QPushButton::clicked, this, [this, apply] {
			apply([](Graphic &c) {
				c.perso.dx = c.perso.dy = c.perso.angle = 0;
				c.perso.echelle = 100;
			});
			QTimer::singleShot(0, this, [this] { buildEditor(); });
		});
		form->addRow(QString(), resetPos);
	}

	// Colours, background, font and durations: verse designs, name bars, tickers.
	if (g.kind == GraphicKind::Verse || g.kind == GraphicKind::NameBar || g.kind == GraphicKind::Ticker) {
		auto *mode = new QComboBox;
		mode->addItem(T("Celui du modèle (avec vos couleurs)"), QString());
		mode->addItem(T("Couleur unie"), QString("couleur"));
		mode->addItem(T("Dégradé (fond 1 → fond 2)"), QString("degrade"));
		mode->addItem(T("Image"), QString("image"));
		mode->addItem(T("Vidéo en boucle"), QString("video"));
		mode->addItem(T("Transparent"), QString("transparent"));
		mode->setCurrentIndex(std::max(0, mode->findData(g.perso.fond)));
		// Name bars draw their own surfaces: colours only.
		if (g.kind != GraphicKind::NameBar)
			form->addRow(lbl(g.kind == GraphicKind::Ticker ? T("Fond du bandeau") : T("Fond de la carte"), "formLabel"), mode);
		else
			mode->hide();
		connect(mode, &QComboBox::currentIndexChanged, this, [this, apply, mode](int) {
			const QString v = mode->currentData().toString();
			const QString cur = m_h->graphics()[m_selected].perso.image;
			const bool video = v == "video";
			if ((v == "image" || video) && (cur.isEmpty() || hdraw::isVideoFile(cur) != video)) {
				const QString f = QFileDialog::getOpenFileName(
					this, video ? T("Vidéo du fond") : T("Image du fond"), QString(),
					video ? T("Vidéos (*.mp4 *.mov *.m4v *.webm)") : T("Images (*.png *.jpg *.jpeg *.webp *.svg)"));
				if (f.isEmpty())
					return;
				const QString copy = Habillage::importImage(f);
				apply([&](Graphic &c) { c.perso.image = copy; });
			}
			apply([&](Graphic &c) { c.perso.fond = v; });
		});
		struct ColorField {
			const char *label;
			QColor Perso::*field;
			QColor def;
		};
		const QVector<ColorField> fields = {
			{"Fond 1", &Perso::fill, hdraw::kNight},
			{"Fond 2 (dégradé)", &Perso::fill2, QColor("#123A9C")},
			{"Accent", &Perso::accent, hdraw::kBlue},
			{"Accent 2", &Perso::accent2, hdraw::kRed},
			{"Couleur claire", &Perso::light, hdraw::kSky},
			{"Texte", &Perso::text, Qt::white},
			{"Référence", &Perso::ref, hdraw::kSky},
		};
		auto *grid = new QGridLayout;
		grid->setHorizontalSpacing(8);
		grid->setVerticalSpacing(6);
		int cell = 0;
		for (int i = 0; i < fields.size(); ++i) {
			const ColorField fdef = fields[i];
			if (g.kind != GraphicKind::Verse && fdef.field == &Perso::ref)
				continue; // only verses have a reference
			const QColor cur = g.perso.*(fdef.field);
			auto *b = new QPushButton(T(fdef.label));
			b->setObjectName("pill");
			b->setToolTip(T("Cliquez pour choisir une couleur. Clic droit : celle du modèle."));
			auto paint = [b](const QColor &c) { // a round dot of the chosen colour
				if (!c.isValid()) {
					b->setIcon(QIcon());
					return;
				}
				QPixmap dot(36, 36);
				dot.fill(Qt::transparent);
				QPainter dp(&dot);
				dp.setRenderHint(QPainter::Antialiasing);
				dp.setPen(QPen(QColor(255, 255, 255, 200), 3));
				dp.setBrush(c);
				dp.drawEllipse(QRectF(2, 2, 32, 32));
				dp.end();
				dot.setDevicePixelRatio(2);
				b->setIcon(QIcon(dot));
				b->setIconSize(QSize(18, 18));
			};
			paint(cur);
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(b, &QPushButton::clicked, this, [this, apply, fdef, paint] {
				const QColor start = m_h->graphics()[m_selected].perso.*(fdef.field);
				QColorDialog pick(start.isValid() ? start : fdef.def, this);
				pick.setWindowTitle(T(fdef.label));
				pick.setOption(QColorDialog::ShowAlphaChannel);
				// Readable on the dark app (Windows and Linux use Qt's own picker).
				pick.setStyleSheet(
					"QWidget { background: #0B1238; color: white; }"
					"QPushButton { background: #1E5BFF; color: white; border: none; border-radius: 8px;"
					" padding: 6px 14px; min-width: 70px; }"
					"QPushButton:hover { background: #3B74FF; }"
					"QLineEdit, QSpinBox { background: #070B24; color: white; border: 1px solid"
					" rgba(126,166,255,0.45); border-radius: 6px; padding: 3px 6px; }");
				const QColor c = pick.exec() == QDialog::Accepted ? pick.currentColor() : QColor();
				if (!c.isValid())
					return;
				paint(c);
				apply([&](Graphic &g2) { g2.perso.*(fdef.field) = c; });
			});
			connect(b, &QWidget::customContextMenuRequested, this, [apply, fdef, paint](const QPoint &) {
				paint(QColor());
				apply([&](Graphic &g2) { g2.perso.*(fdef.field) = QColor(); });
			});
			grid->addWidget(b, cell / 2, cell % 2);
			++cell;
		}
		form->addRow(lbl(T("Couleurs"), "formLabel"), grid);
		auto *readNote = lbl(T("Le texte reste lisible : si une couleur se lit mal sur le fond, il passe en "
				       "blanc ou en foncé tout seul."),
				     "muted");
		readNote->setWordWrap(true);
		form->addRow(QString(), readNote);

		auto *fontBox = new QComboBox;
		fontBox->addItem(T("Celle du modèle"), QString());
		for (const QString &fam : QFontDatabase::families())
			fontBox->addItem(fam, fam);
		fontBox->setCurrentIndex(std::max(0, fontBox->findData(g.perso.police)));
		fontBox->setMaxVisibleItems(20);
		form->addRow(lbl(T("Police"), "formLabel"), fontBox);
		connect(fontBox, &QComboBox::currentIndexChanged, this, [apply, fontBox](int) {
			const QString v = fontBox->currentData().toString();
			apply([&](Graphic &c) { c.perso.police = v; });
		});
		auto *fontRow = new QHBoxLayout;
		auto *importFontB = new QPushButton(T("Ajouter une police (.ttf, .otf)…"));
		importFontB->setObjectName("pill");
		importFontB->setToolTip(T("La police de votre église ou de votre marque : elle reste dans la régie pour tous les graphiques."));
		fontRow->addWidget(importFontB);
		fontRow->addStretch();
		form->addRow(QString(), fontRow);
		connect(importFontB, &QPushButton::clicked, this, [this, apply, fontBox] {
			const QString f = QFileDialog::getOpenFileName(this, T("Ajouter une police"), QDir::homePath(),
								       T("Polices (*.ttf *.otf)"));
			if (f.isEmpty())
				return;
			const QString fam = hdraw::importFont(f);
			if (fam.isEmpty()) {
				QMessageBox::information(this, T("Ajouter une police"), T("Ce fichier n'est pas une police lisible."));
				return;
			}
			if (fontBox->findData(fam) < 0)
				fontBox->insertItem(1, fam, fam);
			fontBox->setCurrentIndex(fontBox->findData(fam));
		});

		auto *styleRow = new QHBoxLayout;
		auto *weight = new QComboBox;
		weight->addItem(T("Graisse du modèle"), 0);
		weight->addItem(T("Fine"), 1);
		weight->addItem(T("Normale"), 2);
		weight->addItem(T("Grasse"), 3);
		weight->addItem(T("Très grasse"), 4);
		weight->setCurrentIndex(std::max(0, weight->findData(g.perso.graisse)));
		auto *italic = new QCheckBox(T("Italique"));
		italic->setChecked(g.perso.italique);
		styleRow->addWidget(weight, 1);
		styleRow->addWidget(italic);
		form->addRow(lbl(T("Style du texte"), "formLabel"), styleRow);
		connect(weight, &QComboBox::currentIndexChanged, this, [apply, weight](int) {
			const int v = weight->currentData().toInt();
			apply([&](Graphic &c) { c.perso.graisse = v; });
		});
		connect(italic, &QCheckBox::toggled, this, [apply](bool on) { apply([&](Graphic &c) { c.perso.italique = on; }); });

		auto *textSize = new QSpinBox;
		textSize->setRange(30, 300);
		textSize->setSingleStep(5);
		textSize->setSuffix(" %");
		textSize->setValue(g.perso.texte);
		textSize->setToolTip(T("Seulement les lettres : le cadre garde sa taille (la taille du graphique se règle plus bas)."));
		form->addRow(lbl(T("Taille du texte"), "formLabel"), textSize);
		connect(textSize, &QSpinBox::valueChanged, this, [apply](int v) { apply([&](Graphic &c) { c.perso.texte = v; }); });

		auto *drow = new QHBoxLayout;
		auto ms = [&](int value) {
			auto *sp = new QSpinBox;
			sp->setRange(0, 5000);
			sp->setSingleStep(100);
			sp->setSuffix(" ms");
			sp->setSpecialValueText(T("auto"));
			sp->setValue(value);
			return sp;
		};
		auto *msIn = ms(g.perso.msIn), *msOut = ms(g.perso.msOut);
		drow->addWidget(lbl(T("Entrée"), "formLabel"));
		drow->addWidget(msIn, 1);
		drow->addWidget(lbl(T("Sortie"), "formLabel"));
		drow->addWidget(msOut, 1);
		form->addRow(lbl(T("Durées"), "formLabel"), drow);
		connect(msIn, &QSpinBox::valueChanged, this, [apply](int v) { apply([&](Graphic &c) { c.perso.msIn = v; }); });
		connect(msOut, &QSpinBox::valueChanged, this, [apply](int v) { apply([&](Graphic &c) { c.perso.msOut = v; }); });

		auto *resetAll = new QPushButton(T("Tout rétablir par défaut"));
		resetAll->setObjectName("pill");
		resetAll->setToolTip(T("Couleurs, fond, police, durées, place, taille et animations du texte d'origine"));
		connect(resetAll, &QPushButton::clicked, this, [this, apply] {
			apply([](Graphic &c) {
				c.perso = Perso();
				c.textIn.clear();
				c.textOut.clear();
			});
			QTimer::singleShot(0, this, [this] { buildEditor(); });
		});
		form->addRow(QString(), resetAll);
	}

	// Keep this customised graphic as a template, for every project.
	{
		auto *saveTpl = new QPushButton(T("Enregistrer comme modèle…"));
		saveTpl->setObjectName("pill");
		saveTpl->setToolTip(T("Le graphique avec vos couleurs, fond, police, place et animations, réutilisable "
				      "dans « + Ajouter › Mes modèles »."));
		connect(saveTpl, &QPushButton::clicked, this, [this, idx] {
			const Graphic cur = m_h->graphics().value(idx);
			bool ok = false;
			const QString name = QInputDialog::getText(this, T("Enregistrer comme modèle"), T("Nom du modèle :"),
								   QLineEdit::Normal,
								   cur.title.isEmpty() ? Habillage::kindLabel(cur.kind) : cur.title, &ok);
			if (ok && !name.trimmed().isEmpty())
				Habillage::saveTemplate(name.trimmed(), cur);
		});
		form->addRow(QString(), saveTpl);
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

void HabillageDialog::openLibrary()
{
	LibraryDialog d(m_h, m_engine->grabProgram(true), this);
	if (d.exec() != QDialog::Accepted)
		return;
	int last = -1;
	for (int i : d.chosen())
		last = m_h->add(hstyle::library()[i].g);
	if (last < 0)
		return;
	rebuildRows();
	select(last);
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
		const bool video = hdraw::isVideoFile(f);
		if (!video && QImage(f).isNull())
			continue;
		Graphic g = Habillage::example(GraphicKind::Image);
		g.title = QFileInfo(f).completeBaseName();
		g.tag = Habillage::importImage(f);
		// A picture the size of the program is a full-screen habillage; a
		// smaller one starts in the top-left corner. A video banner: its first frame.
		const QImage img = video ? hdraw::videoFrame(g.tag, 4096, 4096) : QImage(g.tag);
		if (img.isNull())
			continue;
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
