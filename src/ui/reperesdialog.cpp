#include "reperesdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/edit/editbridge.h"
#include "core/studio.h"
#include <QClipboard>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTime>
#include <QVBoxLayout>

static QLabel *rlbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

ReperesDialog::ReperesDialog(Studio *studio, qint64 offsetMs, std::function<void()> openMontage, QWidget *parent)
	: QDialog(parent), m_studio(studio), m_offset(offsetMs)
{
	setWindowTitle(T("Repères"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#row { background: #0D1846; border-radius: 12px; }
QLabel#time { font-family: "Sora"; font-size: 15px; font-weight: 600; color: white; min-width: 74px; }
QLabel#kind { border-radius: 9px; padding: 2px 10px; font-size: 11px; font-weight: 700; color: #070B24; }
QLineEdit#name { background: transparent; border: none; border-bottom: 1px solid rgba(126,166,255,0.35); padding: 4px 0; font-weight: 600; font-size: 14px; color: white; }
QLineEdit#name:focus { border-bottom-color: #7EA6FF; }
QPushButton#small { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 6px 12px; font-weight: 600; }
QPushButton#small:hover { border-color: #7EA6FF; }
QPushButton#small:disabled { color: rgba(255,255,255,0.35); border-color: rgba(126,166,255,0.2); }
QPushButton#ghost { background: transparent; border: none; color: rgba(255,255,255,0.55); padding: 6px 4px; }
QPushButton#ghost:hover { color: #FF3D57; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
)");
	resize(760, 640);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(12);
	root->addWidget(rlbl(T("Les <b>repères</b> du direct"), "h1"));
	auto *help = rlbl(T("★ Moment fort (touche M) · ✂ début puis fin d'un passage à couper (touche X) · ▣ Chapitre "
			    "(touche N). Ils sont écrits à côté de l'enregistrement et s'affichent dans le studio de "
			    "montage."),
			  "muted");
	help->setWordWrap(true);
	root->addWidget(help);

	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *inner = new QWidget;
	m_list = new QVBoxLayout(inner);
	m_list->setContentsMargins(0, 0, 0, 0);
	m_list->setSpacing(8);
	scroll->setWidget(inner);
	root->addWidget(scroll, 1);

	m_info = rlbl(QString(), "muted");
	m_info->setWordWrap(true);
	root->addWidget(m_info);

	auto *foot = new QHBoxLayout;
	auto *chapter = new QPushButton(T("▣  Nouveau chapitre"));
	chapter->setObjectName("small");
	connect(chapter, &QPushButton::clicked, this, [this] { m_studio->addMarker(Marker::Chapter); });
	auto *copy = new QPushButton(T("Copier les chapitres YouTube"));
	copy->setObjectName("small");
	copy->setToolTip(T("À coller dans la description de la vidéo : YouTube découpe la vidéo en chapitres."));
	connect(copy, &QPushButton::clicked, this, [this] {
		QGuiApplication::clipboard()->setText(chapters());
		m_info->setText(T("Copié. Collez dans la description YouTube :\n") + chapters());
	});
	auto *montage = new QPushButton(T("Ouvrir l'enregistrement dans le montage"));
	montage->setObjectName("small");
	montage->setEnabled(bool(openMontage));
	montage->setToolTip(openMontage ? T("Le dernier enregistrement s'ouvre avec ses repères et ses sous-titres.")
					: T("Disponible quand un enregistrement est terminé."));
	connect(montage, &QPushButton::clicked, this, [this, openMontage] {
		accept();
		openMontage();
	});
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(chapter);
	foot->addWidget(copy);
	foot->addWidget(montage);
	foot->addStretch();
	foot->addWidget(close);
	root->addLayout(foot);

	connect(studio, &Studio::markerAdded, this, &ReperesDialog::rebuild);
	connect(studio, &Studio::markersChanged, this, &ReperesDialog::rebuild);
	rebuild();
}

QString ReperesDialog::chapters() const
{
	QVector<edit::Repere> list;
	for (const Marker &m : m_studio->markers())
		if (m.kind == Marker::Chapter && m.msFromStart >= m_offset)
			list.push_back({m.msFromStart - m_offset, "chapitre", m.title});
	return edit::youtubeChapters(list);
}

void ReperesDialog::rebuild()
{
	while (QLayoutItem *it = m_list->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	const auto &markers = m_studio->markers();
	int shown = 0;
	for (int i = int(markers.size()) - 1; i >= 0; --i) { // newest first
		const Marker &m = markers[i];
		const qint64 t = m.msFromStart - (m.msFromStart >= m_offset ? m_offset : 0);
		auto *row = new QFrame;
		row->setObjectName("row");
		auto *h = new QHBoxLayout(row);
		h->setContentsMargins(14, 8, 10, 8);
		h->setSpacing(12);
		h->addWidget(rlbl(QTime(0, 0).addMSecs(int(t)).toString("hh:mm:ss"), "time"));
		const QString kind = m.kind == Marker::Highlight ? T("★ Moment fort")
				     : m.kind == Marker::Cut	 ? T("✂ À couper")
								 : T("▣ Chapitre");
		auto *badge = rlbl(kind, "kind");
		badge->setStyleSheet(QString("background: %1;").arg(m.kind == Marker::Highlight ? "#FFC24B"
								      : m.kind == Marker::Cut	  ? "#FF8095"
												  : "#7EA6FF"));
		h->addWidget(badge);
		auto *name = new QLineEdit(m.title);
		name->setObjectName("name");
		name->setPlaceholderText(m.shot.isEmpty() ? T("Nom du repère") : QString(T("Plan : %1")).arg(m.shot));
		connect(name, &QLineEdit::editingFinished, this, [this, i, name] {
			if (i < m_studio->markers().size() && name->text() != m_studio->markers()[i].title) {
				QSignalBlocker block(m_studio);
				m_studio->setMarkerTitle(i, name->text());
			}
		});
		h->addWidget(name, 1);
		auto *rm = new QPushButton(T("Retirer"));
		rm->setObjectName("ghost");
		rm->setCursor(Qt::PointingHandCursor);
		connect(rm, &QPushButton::clicked, this, [this, i] { m_studio->removeMarker(i); });
		h->addWidget(rm);
		m_list->addWidget(row);
		++shown;
	}
	if (!shown) {
		auto *e = rlbl(T("Aucun repère pour l'instant. Pendant le direct, appuyez sur M, X ou N."), "muted");
		e->setAlignment(Qt::AlignCenter);
		m_list->addWidget(e);
	}
	m_list->addStretch();
	int cuts = 0;
	for (const Marker &m : markers)
		cuts += m.kind == Marker::Cut;
	m_info->setText(cuts % 2 ? T("Un passage à couper est ouvert : appuyez encore sur X à la fin du passage.")
				 : QString());
}
