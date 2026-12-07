#include "guestsdialog.h"
#include "i18n.h"
#include "sourcedisplay.h"
#include "theme.h"
#include "qr.h"
#include "core/guests.h"
#include "core/studio.h"
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

static QLabel *glbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

GuestsDialog::GuestsDialog(Studio *studio, GuestHub *hub, QWidget *parent)
	: QDialog(parent), m_studio(studio), m_hub(hub)
{
	setWindowTitle(T("Invités à distance"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#gname { font-family: "Sora"; font-size: 17px; font-weight: 600; }
QLabel#link { color: #7EA6FF; font-size: 12px; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#thumb { background: #000; border-radius: 10px; }
QLabel#state { border-radius: 10px; padding: 3px 10px; font-weight: 700; font-size: 12px; background: #1A2A6B; color: #7EA6FF; }
QLabel#state[s="ok"] { background: #22C55E; color: #04210F; }
QLabel#state[s="lost"] { background: #FF3D57; color: #fff; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 16px; padding: 8px 18px; font-weight: 700; color: #fff; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
QLineEdit { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 8px 12px; color: #fff; }
QComboBox { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 12px; padding: 6px 12px; color: #fff; }
QComboBox QAbstractItemView { background: #0D1846; color: #fff; selection-background-color: #1A5BFF; }
)");
	resize(940, 700);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(glbl(T("Invités <b>à distance</b>"), "h1"));
	head->addStretch();
	head->addWidget(glbl(T("Un lien par invité · rien à installer pour lui"), "muted"));
	root->addLayout(head);

	auto *add = new QFrame;
	add->setObjectName("card");
	auto *al = new QHBoxLayout(add);
	al->setContentsMargins(16, 12, 16, 12);
	al->addWidget(glbl(T("NOUVEL INVITÉ"), "eyebrow"));
	m_name = new QLineEdit;
	m_name->setPlaceholderText(T("Nom du plan, par exemple « Dr Amani »"));
	al->addWidget(m_name, 1);
	auto *go = new QPushButton(T("+ Créer le lien"));
	go->setObjectName("pillPrimary");
	go->setCursor(Qt::PointingHandCursor);
	connect(go, &QPushButton::clicked, this, &GuestsDialog::invite);
	connect(m_name, &QLineEdit::returnPressed, this, &GuestsDialog::invite);
	al->addWidget(go);
	root->addWidget(add);

	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *inner = new QWidget;
	m_list = new QVBoxLayout(inner);
	m_list->setContentsMargins(0, 0, 0, 0);
	m_list->setSpacing(10);
	scroll->setWidget(inner);
	root->addWidget(scroll, 1);

	auto *where = new QFrame;
	where->setObjectName("card");
	auto *wl = new QVBoxLayout(where);
	wl->setContentsMargins(16, 12, 16, 12);
	auto *wr = new QHBoxLayout;
	wr->addWidget(glbl(T("OÙ LES INVITÉS SE CONNECTENT"), "eyebrow"));
	wr->addStretch();
	m_where = new QComboBox;
	m_where->addItem(T("Par Internet · studiospace.me"));
	m_where->addItem(T("Cet ordinateur · même réseau"));
	m_where->setCurrentIndex(m_hub->localRelay() ? 1 : 0);
	wr->addWidget(m_where);
	wl->addLayout(wr);
	m_whereInfo = glbl("", "muted");
	m_whereInfo->setWordWrap(true);
	wl->addWidget(m_whereInfo);
	root->addWidget(where);
	auto explain = [this] {
		m_whereInfo->setText(m_where->currentIndex() == 0
					     ? T("Les invités ouvrent le lien de n'importe où. Les images vont directement de "
						 "leur téléphone à la régie ; le relais ne sert qu'à se trouver.")
					     : T("La régie sert elle-même la page invité, pour un essai dans le navigateur de "
						 "cet ordinateur. Les téléphones refusent la caméra sur cette page non "
						 "sécurisée : pour eux, gardez « Par Internet »."));
		if (m_where->currentIndex() == 0)
			m_whereInfo->setText(m_whereInfo->text() + "\n" +
					     (m_hub->hasTurn()
						      ? T("Relais entre réseaux actif : un invité en 4G ou derrière le pare-feu "
							  "d'une entreprise passe toujours.")
						      : T("Relais entre réseaux pas encore activé : la plupart des invités passent, "
							  "mais certains réseaux mobiles ou d'entreprise peuvent bloquer l'image.")));
	};
	explain();
	connect(m_where, &QComboBox::currentIndexChanged, this, [this, explain](int i) {
		if (i == 1)
			m_hub->useLocalRelay();
		else
			m_hub->setRelay(GuestHub::defaultRelay(), GuestHub::defaultPage());
		explain();
		m_signature.clear();
		rebuild();
	});

	auto *foot = new QHBoxLayout;
	foot->addWidget(glbl(T("Conseil : demandez à l'invité de mettre des écouteurs."), "muted"));
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);

	connect(m_hub, &GuestHub::changed, this, &GuestsDialog::rebuild);
	auto *t = new QTimer(this);
	connect(t, &QTimer::timeout, this, &GuestsDialog::rebuild);
	t->start(1000);
	rebuild();
}

void GuestsDialog::invite()
{
	QString name = m_name->text().trimmed();
	if (name.isEmpty())
		name = T("Invité");
	const QString room = guests::newRoom();
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "room", room.toUtf8().constData());
	obs_source_t *src = obs_source_create(guests::kVideoId, name.toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	if (!src)
		return;
	m_studio->addShot(name, T("Invité à distance"), T("Avec invité"), src);
	obs_source_release(src);
	m_hub->requestAudio(room, name);
	QGuiApplication::clipboard()->setText(m_hub->linkFor(room));
	m_name->clear();
	m_signature.clear();
	rebuild();
}

void GuestsDialog::rebuild()
{
	const auto list = m_hub->guests();
	QString sig;
	for (const auto &g : list)
		sig += g.room + g.name + g.guestName + QString::number(g.state) + QString::number(g.width) + "|";
	sig += m_hub->pageUrl();
	if (sig == m_signature)
		return;
	m_signature = sig;
	while (QLayoutItem *it = m_list->takeAt(0)) {
		if (it->widget())
			it->widget()->deleteLater();
		delete it;
	}
	if (list.isEmpty()) {
		auto *empty = glbl(T("Aucun invité pour l'instant. Écrivez un nom ci-dessus : le lien est créé et copié, "
				     "il ne reste qu'à l'envoyer."),
				   "muted");
		empty->setWordWrap(true);
		m_list->addWidget(empty);
	}
	for (const auto &g : list) {
		auto *card = new QFrame;
		card->setObjectName("card");
		auto *cl = new QHBoxLayout(card);
		cl->setContentsMargins(12, 12, 16, 12);
		cl->setSpacing(14);
		auto *thumb = new QFrame;
		thumb->setObjectName("thumb");
		thumb->setFixedSize(208, 117);
		auto *tl = new QVBoxLayout(thumb);
		tl->setContentsMargins(0, 0, 0, 0);
		auto *disp = new SourceDisplay;
		if (obs_source_t *v = m_hub->videoSource(g.room)) {
			disp->setSource(v);
			obs_source_release(v);
		}
		tl->addWidget(disp);
		cl->addWidget(thumb);

		auto *mid = new QVBoxLayout;
		mid->setSpacing(6);
		auto *top = new QHBoxLayout;
		top->addWidget(glbl(g.name, "gname"));
		if (g.camera)
			top->addWidget(glbl(T("Caméra téléphone"), "muted"));
		auto *state = glbl(GuestHub::stateLabel(g.state), "state");
		state->setProperty("s", g.state == GuestHub::Connected ? "ok" : g.state == GuestHub::Lost ? "lost" : "");
		top->addWidget(state);
		top->addStretch();
		mid->addLayout(top);
		QString detail;
		if (!g.guestName.isEmpty())
			detail = QString(T("S'est présenté comme « %1 »")).arg(g.guestName);
		if (g.width > 0)
			detail += (detail.isEmpty() ? "" : " · ") + QString("%1×%2").arg(g.width).arg(g.height);
		if (detail.isEmpty())
			detail = T("Le lien n'a pas encore été ouvert.");
		else if (g.camera && g.width > 0)
			detail = QString("%1×%2").arg(g.width).arg(g.height);
		mid->addWidget(glbl(detail, "muted"));
		const QString link = m_hub->linkFor(g.room);
		auto *l = glbl(link, "link");
		l->setTextInteractionFlags(Qt::TextSelectableByMouse);
		l->setMaximumWidth(560);
		l->setText(l->fontMetrics().elidedText(link, Qt::ElideMiddle, 560));
		mid->addWidget(l);
		auto *btns = new QHBoxLayout;
		auto *copy = new QPushButton(T("Copier le lien"));
		copy->setObjectName("pill");
		connect(copy, &QPushButton::clicked, this, [link] { QGuiApplication::clipboard()->setText(link); });
		btns->addWidget(copy);
		auto *open = new QPushButton(T("Ouvrir ici"));
		open->setObjectName("pill");
		connect(open, &QPushButton::clicked, this, [link] { QDesktopServices::openUrl(QUrl(link)); });
		btns->addWidget(open);
		if (g.state != GuestHub::Waiting) {
			auto *hang = new QPushButton(T("Raccrocher"));
			hang->setObjectName("pill");
			const QString room = g.room;
			connect(hang, &QPushButton::clicked, this, [this, room] { m_hub->hangUp(room); });
			btns->addWidget(hang);
		}
		btns->addStretch();
		mid->addLayout(btns);
		cl->addLayout(mid, 1);
		auto *qr = new QLabel;
		qr->setPixmap(QPixmap::fromImage(qrImage(link, 117)));
		qr->setToolTip(T("À scanner avec le téléphone"));
		cl->addWidget(qr, 0, Qt::AlignTop);
		m_list->addWidget(card);
	}
	m_list->addStretch();
}
