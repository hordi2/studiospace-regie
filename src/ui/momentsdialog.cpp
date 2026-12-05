#include "momentsdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/broadcaster.h"
#include "core/moments.h"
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
	root->addLayout(head);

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
		meta->addWidget(mlbl(mo.when.toString(T("dd/MM · HH:mm:ss")), "muted"));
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

bool MomentsDialog::eventFilter(QObject *o, QEvent *e)
{
	if (e->type() == QEvent::MouseButtonRelease && o->property("file").isValid()) {
		openFile(o->property("file").toString());
		return true;
	}
	return QDialog::eventFilter(o, e);
}
