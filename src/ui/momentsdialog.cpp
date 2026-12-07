#include "momentsdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/broadcaster.h"
#include "core/moments.h"
#include "core/appsettings.h"
#include "core/edit/editbridge.h"
#include "core/edit/editexport.h"
#include "core/edit/editrender.h"
#include "studiomontage.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QMessageBox>
#include <QProgressDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

static QLabel *mlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

static void openFile(const QString &path)
{
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

// The program picture with rounded corners and a "▶ 30 s" badge.
static QPixmap thumbnail(const Moment &m, QSize size)
{
	QPixmap pm(size);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	QPainterPath clip;
	clip.addRoundedRect(QRectF(QPointF(0, 0), QSizeF(size)), 12, 12);
	p.setClipPath(clip);
	p.fillRect(pm.rect(), QColor("#070B24"));
	QImage img(m.thumb);
	if (!img.isNull())
		p.drawImage(pm.rect(), img.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
	const QString badge = QString("▶  %1 s").arg(m.seconds);
	QFont f("DM Sans", 10, QFont::DemiBold);
	p.setFont(f);
	const int bw = QFontMetrics(f).horizontalAdvance(badge) + 20;
	const QRect br(10, size.height() - 34, bw, 24);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(7, 11, 36, 210));
	p.drawRoundedRect(br, 12, 12);
	p.setPen(Qt::white);
	p.drawText(br, Qt::AlignCenter, badge);
	return pm;
}

static QVector<edit::SubLine> subLines(const Moment &m)
{
	QVector<edit::SubLine> out;
	for (const Moment::Line &l : m.lines)
		out.push_back({l.a, l.b, l.text});
	return out;
}

static QString safeName(QString s)
{
	static const QString bad = QStringLiteral("\\/:*?\"<>|");
	for (QChar &c : s)
		if (bad.contains(c))
			c = '-';
	return s.trimmed().isEmpty() ? QStringLiteral("Extrait") : s.trimmed();
}

namespace {
// "Prêt à poster": the clip arranged for a network (vertical, square…), with
// its title, what was said as subtitles and the logo, written as a new MP4.
class PostDialog : public QDialog {
public:
	PostDialog(const Moment &m, const QString &folder, QWidget *parent) : QDialog(parent), m_m(m), m_folder(folder)
	{
		setWindowTitle(T("Prêt à poster"));
		setStyleSheet(parent ? parent->styleSheet() : theme::styleSheet());
		resize(900, 620);
		auto *root = new QHBoxLayout(this);
		root->setContentsMargins(22, 18, 22, 18);
		root->setSpacing(22);
		m_preview = new QLabel;
		m_preview->setFixedSize(300, 534);
		m_preview->setAlignment(Qt::AlignCenter);
		m_preview->setStyleSheet("background: #04071a; border-radius: 16px;");
		root->addWidget(m_preview);
		auto *v = new QVBoxLayout;
		v->setSpacing(10);
		v->addWidget(mlbl(T("Prêt à <b>poster</b>"), "h1"));
		auto *help = mlbl(T("L'extrait est recadré pour le réseau choisi, avec son titre, les sous-titres de ce qui a "
				    "été dit et le logo. Un nouveau fichier MP4 est écrit à côté de l'extrait."),
				  "muted");
		help->setWordWrap(true);
		v->addWidget(help);
		v->addWidget(mlbl(T("Format"), "title"));
		auto *grid = new QGridLayout;
		grid->setSpacing(8);
		m_formats = new QButtonGroup(this);
		const QList<QPair<QString, QString>> formats = {{"9:16", T("9:16 · TikTok, Reels, Shorts, Statut")},
							       {"1:1", T("1:1 · Instagram, Facebook")},
							       {"4:5", T("4:5 · Fil Instagram")},
							       {"16:9", T("16:9 · YouTube, site")}};
		for (int i = 0; i < formats.size(); ++i) {
			auto *b = new QPushButton(formats[i].second);
			b->setObjectName("small");
			b->setCheckable(true);
			b->setProperty("fmt", formats[i].first);
			b->setStyleSheet("QPushButton:checked { background: #1A5BFF; border-color: #1A5BFF; }");
			m_formats->addButton(b, i);
			grid->addWidget(b, i / 2, i % 2);
		}
		m_formats->button(0)->setChecked(true);
		v->addLayout(grid);
		v->addWidget(mlbl(T("Titre affiché au début"), "title"));
		m_title = new QLineEdit(m.title);
		m_title->setObjectName("name");
		m_title->setPlaceholderText(T("Sans titre"));
		v->addWidget(m_title);
		m_subs = new QCheckBox(m.lines.isEmpty() ? T("Sous-titres (aucune phrase reconnue pendant cet extrait)")
							 : QString(T("Sous-titres incrustés (%1 phrases)")).arg(m.lines.size()));
		m_subs->setChecked(!m.lines.isEmpty());
		m_subs->setEnabled(!m.lines.isEmpty());
		m_subs->setToolTip(T("Les phrases viennent des sous-titres en direct (touche S) pendant l'extrait."));
		v->addWidget(m_subs);
		m_logo = new QCheckBox(T("Logo StudioSpace dans le coin"));
		m_logo->setChecked(appsettings::get("moments/logo", true).toBool());
		v->addWidget(m_logo);
		m_hd = new QCheckBox(T("Qualité 4K (plus long à écrire)"));
		v->addWidget(m_hd);
		v->addStretch();
		m_status = mlbl(QString(), "muted");
		m_status->setWordWrap(true);
		v->addWidget(m_status);
		auto *btns = new QHBoxLayout;
		auto *cancel = new QPushButton(T("Fermer"));
		cancel->setObjectName("small");
		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		auto *go = new QPushButton(T("Écrire le fichier"));
		go->setObjectName("pill");
		connect(go, &QPushButton::clicked, this, [this] { write(); });
		btns->addStretch();
		btns->addWidget(cancel);
		btns->addWidget(go);
		v->addLayout(btns);
		root->addLayout(v, 1);
		connect(m_formats, &QButtonGroup::idClicked, this, [this] { refresh(); });
		connect(m_title, &QLineEdit::editingFinished, this, [this] { refresh(); });
		connect(m_subs, &QCheckBox::toggled, this, [this] { refresh(); });
		connect(m_logo, &QCheckBox::toggled, this, [this] { refresh(); });
		refresh();
	}

private:
	QString format() const { return m_formats->checkedButton()->property("fmt").toString(); }
	QString source() const
	{
		// The régie's own vertical picture is better framed than a crop of the 16:9.
		if (format() == "9:16" && !m_m.vpath.isEmpty() && QFile::exists(m_m.vpath))
			return m_m.vpath;
		return !m_m.path.isEmpty() ? m_m.path : m_m.vpath;
	}
	edit::Project build(int shortSide, QString *err = nullptr) const
	{
		edit::PostOptions o;
		o.format = format();
		o.shortSide = shortSide;
		o.title = m_title->text();
		o.logo = m_logo->isChecked();
		o.lines = subLines(m_m);
		o.burnSubtitles = m_subs->isChecked();
		return edit::forPost(source(), o, err);
	}
	void refresh()
	{
		QString err;
		const edit::Project p = build(540, &err);
		if (p.clips.isEmpty()) {
			m_preview->setText(T("Extrait illisible"));
			m_status->setText(err);
			return;
		}
		// A picture a little after the start: title and first words visible.
		qint64 at = std::min<qint64>(1600, p.duration() / 2);
		for (const edit::SubLine &l : p.subtitles)
			if (p.burnSubtitles && l.a > 0 && l.a < p.duration() - 500) {
				at = std::max(at, l.a + 300);
				break;
			}
		const double ar = double(p.width) / p.height;
		const QSize box = m_preview->size();
		const QSize sz = ar > double(box.width()) / box.height() ? QSize(box.width(), int(box.width() / ar))
									 : QSize(int(box.height() * ar), box.height());
		QImage img = m_renderer.render(p, at, sz.width() * 2, sz.height() * 2);
		img.setDevicePixelRatio(2);
		m_preview->setPixmap(QPixmap::fromImage(img));
		m_status->setText(QString(T("%1 × %2 · %3 s")).arg(p.width).arg(p.height).arg(p.duration() / 1000));
	}
	void write()
	{
		appsettings::set("moments/logo", m_logo->isChecked());
		QString err;
		const edit::Project p = build(m_hd->isChecked() ? 2160 : 1080, &err);
		if (p.clips.isEmpty()) {
			QMessageBox::warning(this, T("Prêt à poster"), err);
			return;
		}
		edit::ExportSettings es;
		es.path = m_folder + "/" + safeName(m_title->text()) + " · " + QString(format()).replace(':', '-') + ".mp4";
		QProgressDialog prog(T("Écriture de l'extrait…"), T("Annuler"), 0, 100, this);
		prog.setWindowModality(Qt::WindowModal);
		prog.setMinimumDuration(0);
		const edit::ExportResult r = edit::exportProject(p, es, [&prog](double f) {
			prog.setValue(int(f * 100));
			QApplication::processEvents();
			return !prog.wasCanceled();
		});
		prog.close();
		if (!r.ok) {
			m_status->setText(QString(T("Pas écrit : %1")).arg(r.error));
			return;
		}
		m_status->setText(QString(T("Écrit en %1 s : %2")).arg(r.seconds, 0, 'f', 1).arg(QFileInfo(es.path).fileName()));
		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(es.path).absolutePath()));
	}

	Moment m_m;
	QString m_folder;
	QLabel *m_preview = nullptr, *m_status = nullptr;
	QButtonGroup *m_formats = nullptr;
	QLineEdit *m_title = nullptr;
	QCheckBox *m_subs = nullptr, *m_logo = nullptr, *m_hd = nullptr;
	mutable edit::Renderer m_renderer;
};
} // namespace

MomentsDialog::MomentsDialog(Moments *m, Broadcaster *b, QWidget *parent)
	: QDialog(parent), m_moments(m), m_broadcaster(b)
{
	setWindowTitle(T("Moments forts"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QLabel#title { font-weight: 600; font-size: 14px; }
QLabel#fmt { background: #1A5BFF; color: white; border-radius: 9px; padding: 2px 9px; font-size: 11px; font-weight: 700; }
QLabel#fmtOff { background: transparent; color: rgba(126,166,255,0.55); border: 1px solid rgba(126,166,255,0.35); border-radius: 9px; padding: 1px 8px; font-size: 11px; }
QLineEdit#name { background: transparent; border: none; border-bottom: 1px solid rgba(126,166,255,0.35); padding: 4px 0; font-weight: 600; font-size: 14px; }
QLineEdit#name:focus { border-bottom-color: #7EA6FF; }
QPushButton#small { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 6px 12px; font-weight: 600; }
QPushButton#small:hover { border-color: #7EA6FF; }
QPushButton#ghost { background: transparent; border: none; color: rgba(255,255,255,0.55); padding: 6px 4px; }
QPushButton#ghost:hover { color: #FF3D57; }
QComboBox { background: #0D1846; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 12px; }
QComboBox:disabled { color: rgba(255,255,255,0.55); border-color: rgba(126,166,255,0.25); }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
)");
	resize(1060, 760);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);

	auto *head = new QHBoxLayout;
	head->addWidget(mlbl(T("Moments <b>forts</b>"), "h1"));
	head->addStretch();
	head->addWidget(mlbl(T("Durée de chaque extrait"), "muted"));
	auto *dur = new QComboBox;
	for (int s : {15, 30, 45, 60})
		dur->addItem(QString(T("%1 secondes")).arg(s), s);
	dur->setCurrentIndex(std::max(0, dur->findData(b->momentSeconds())));
	dur->setEnabled(!b->streaming() && !b->recording());
	dur->setToolTip(T("Se règle avant le direct ou l'enregistrement."));
	connect(dur, &QComboBox::currentIndexChanged, this, [b, dur] {
		b->setMomentSeconds(dur->currentData().toInt());
		emit b->stateChanged();
	});
	head->addWidget(dur);
	head->addWidget(mlbl(T("puis après l'appui"), "muted"));
	auto *after = new QComboBox;
	for (int s : {0, 5, 10, 15})
		after->addItem(s ? QString(T("%1 s")).arg(s) : T("rien"), s);
	after->setCurrentIndex(std::max(0, after->findData(b->momentAfter())));
	after->setEnabled(!b->streaming() && !b->recording());
	after->setToolTip(T("Garde aussi quelques secondes après le ★ : la réaction, la fin de la phrase."));
	connect(after, &QComboBox::currentIndexChanged, this, [b, after] {
		b->setMomentAfter(after->currentData().toInt());
		emit b->stateChanged();
	});
	head->addWidget(after);
	root->addLayout(head);
	auto *autoBox = new QCheckBox(T("Repérer tout seul les applaudissements et les cris de joie"));
	autoBox->setChecked(appsettings::get("moments/auto", false).toBool());
	autoBox->setToolTip(T("Quand le son de la salle monte d'un coup pendant plus d'une seconde, un extrait est fait "
			      "automatiquement (au plus un toutes les 45 secondes)."));
	connect(autoBox, &QCheckBox::toggled, this, [](bool on) { appsettings::set("moments/auto", on); });
	root->addWidget(autoBox);

	auto *help = mlbl(QString(T("Pendant le direct ou l'enregistrement, appuyez sur ★ (touche M) : les %1 dernières "
				     "secondes deviennent un extrait MP4 prêt à poster, en 16:9 et aussi en 9:16 si le "
				     "format vertical est allumé."))
				  .arg(b->momentSeconds()),
			  "muted");
	help->setWordWrap(true);
	root->addWidget(help);

	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *inner = new QWidget;
	m_grid = new QGridLayout(inner);
	m_grid->setSpacing(16);
	m_grid->setContentsMargins(0, 0, 0, 0);
	scroll->setWidget(inner);
	root->addWidget(scroll, 1);

	auto *foot = new QHBoxLayout;
	auto *folder = new QPushButton(T("Ouvrir le dossier des extraits"));
	folder->setObjectName("small");
	folder->setCursor(Qt::PointingHandCursor);
	connect(folder, &QPushButton::clicked, this, [b] {
		QDir().mkpath(b->momentsFolder());
		openFile(b->momentsFolder());
	});
	foot->addWidget(folder);
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);

	connect(m, &Moments::changed, this, &MomentsDialog::rebuild);
	rebuild();
}

void MomentsDialog::rebuild()
{
	while (QLayoutItem *it = m_grid->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	const auto &list = m_moments->list();
	if (list.isEmpty()) {
		auto *empty = new QFrame;
		empty->setObjectName("card");
		auto *ev = new QVBoxLayout(empty);
		ev->setContentsMargins(30, 40, 30, 40);
		auto *star = mlbl("★", "h1");
		star->setAlignment(Qt::AlignCenter);
		star->setStyleSheet("font-size: 40px; color: #7EA6FF;");
		ev->addWidget(star);
		auto *t = mlbl(T("Aucun extrait pour l'instant"), "title");
		t->setAlignment(Qt::AlignCenter);
		ev->addWidget(t);
		auto *s = mlbl(T("Lancez le direct ou l'enregistrement, puis appuyez sur ★ quand il se passe quelque chose."),
			       "muted");
		s->setAlignment(Qt::AlignCenter);
		s->setWordWrap(true);
		ev->addWidget(s);
		m_grid->addWidget(empty, 0, 0, 1, 3);
		m_grid->setRowStretch(1, 1);
		return;
	}
	const int cols = 3;
	for (int i = 0; i < list.size(); ++i) {
		const Moment &mo = list[i];
		auto *card = new QFrame;
		card->setObjectName("card");
		auto *cv = new QVBoxLayout(card);
		cv->setContentsMargins(12, 12, 12, 12);
		cv->setSpacing(8);
		auto *pic = new QLabel;
		pic->setPixmap(thumbnail(mo, QSize(296, 166)));
		pic->setCursor(Qt::PointingHandCursor);
		pic->setToolTip(T("Lire l'extrait"));
		cv->addWidget(pic);
		auto *name = new QLineEdit(mo.title);
		name->setObjectName("name");
		connect(name, &QLineEdit::editingFinished, this, [this, i, name] {
			if (name->text() != m_moments->list().value(i).title) {
				QSignalBlocker block(m_moments);
				m_moments->setTitle(i, name->text());
			}
		});
		cv->addWidget(name);
		auto *meta = new QHBoxLayout;
		meta->setSpacing(6);
		meta->addWidget(mlbl(mo.when.toString(T("dd/MM · HH:mm:ss")) + (mo.automatic ? T(" · auto") : QString()),
				     "muted"));
		meta->addStretch();
		const bool ready = !mo.path.isEmpty() || !mo.vpath.isEmpty();
		if (!ready)
			meta->addWidget(mlbl(T("Écriture…"), "muted"));
		meta->addWidget(mlbl("16:9", mo.path.isEmpty() ? "fmtOff" : "fmt"));
		meta->addWidget(mlbl("9:16", mo.vpath.isEmpty() ? "fmtOff" : "fmt"));
		cv->addLayout(meta);
		auto *btns = new QHBoxLayout;
		btns->setSpacing(6);
		const auto button = [&](const QString &text, const QString &path) {
			auto *bt = new QPushButton(text);
			bt->setObjectName("small");
			bt->setCursor(Qt::PointingHandCursor);
			bt->setVisible(!path.isEmpty()); // no file in this format: no button
			connect(bt, &QPushButton::clicked, this, [path] { openFile(path); });
			btns->addWidget(bt);
		};
		button(T("▶  16:9"), mo.path);
		button(T("▶  9:16"), mo.vpath);
		const QString file = !mo.path.isEmpty() ? mo.path : mo.vpath;
		button(T("Dossier"), file.isEmpty() ? QString() : QFileInfo(file).absolutePath());
		btns->addStretch();
		cv->addLayout(btns);
		btns = new QHBoxLayout;
		btns->setSpacing(6);
		auto *post = new QPushButton(T("Prêt à poster…"));
		post->setObjectName("small");
		post->setCursor(Qt::PointingHandCursor);
		post->setEnabled(ready);
		post->setToolTip(T("9:16, 1:1 ou 4:5 avec titre, sous-titres et logo."));
		connect(post, &QPushButton::clicked, this, [this, i] {
			const Moment mo = m_moments->list().value(i);
			const QString f = !mo.path.isEmpty() ? mo.path : mo.vpath;
			PostDialog dlg(mo, QFileInfo(f).absolutePath(), this);
			dlg.exec();
		});
		btns->addWidget(post);
		auto *edit = new QPushButton(T("Monter"));
		edit->setObjectName("small");
		edit->setCursor(Qt::PointingHandCursor);
		edit->setEnabled(ready);
		edit->setToolTip(T("Ouvre l'extrait dans le studio de montage, avec ses sous-titres."));
		connect(edit, &QPushButton::clicked, this, [this, i] { openInEditor(i); });
		btns->addWidget(edit);
		btns->addStretch();
		auto *rm = new QPushButton(T("Retirer"));
		rm->setObjectName("ghost");
		rm->setCursor(Qt::PointingHandCursor);
		rm->setToolTip(T("Retire l'extrait de la liste. Le fichier reste dans le dossier."));
		connect(rm, &QPushButton::clicked, this, [this, i] { m_moments->remove(i); });
		btns->addWidget(rm);
		cv->addLayout(btns);
		if (!mo.path.isEmpty() || !mo.vpath.isEmpty()) {
			const QString first = !mo.path.isEmpty() ? mo.path : mo.vpath;
			pic->installEventFilter(this);
			pic->setProperty("file", first);
		}
		m_grid->addWidget(card, i / cols, i % cols, Qt::AlignTop);
	}
	m_grid->setRowStretch(int(list.size() + cols - 1) / cols, 1);
	for (int c = 0; c < cols; ++c)
		m_grid->setColumnStretch(c, 1);
}

void MomentsDialog::openInEditor(int i)
{
	const Moment mo = m_moments->list().value(i);
	const QString clip = !mo.path.isEmpty() ? mo.path : mo.vpath;
	if (clip.isEmpty())
		return;
	const QFileInfo fi(clip);
	const QString file = fi.absolutePath() + "/" + fi.completeBaseName() + ".studiomontage";
	if (!QFileInfo::exists(file)) {
		edit::PostOptions o;
		o.format = clip == mo.vpath ? "9:16" : "16:9";
		o.title = mo.title;
		o.logo = false;
		o.lines = subLines(mo);
		o.burnSubtitles = !mo.lines.isEmpty();
		QString err;
		edit::Project p = edit::forPost(clip, o, &err);
		p.name = mo.title;
		if (p.clips.isEmpty() || !p.save(file)) {
			QMessageBox::warning(this, T("Studio de montage"), err);
			return;
		}
	}
	StudioMontage dlg(this, file);
	dlg.exec();
}

bool MomentsDialog::eventFilter(QObject *o, QEvent *e)
{
	if (e->type() == QEvent::MouseButtonRelease && o->property("file").isValid()) {
		openFile(o->property("file").toString());
		return true;
	}
	return QDialog::eventFilter(o, e);
}
