#include "chatdialog.h"
#include "core/habillage.h"
#include "core/livechat.h"
#include "i18n.h"
#include "theme.h"
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

static const char *kChatTag = "Chat";

ChatDialog::ChatDialog(LiveChat *chat, Habillage *habillage, QWidget *parent)
	: QDialog(parent), m_chat(chat), m_h(habillage)
{
	setWindowTitle(T("Chat du direct"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#muted { color: #8A95C9; font-size: 12px; }
QListWidget { background: #0D1846; border-radius: 14px; border: 0; padding: 6px; font-size: 14px; }
QListWidget::item { padding: 8px; border-bottom: 1px solid rgba(126,166,255,0.12); }
QListWidget::item:selected { background: #1B4BD8; border-radius: 10px; }
)");
	resize(560, 760);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(24, 20, 24, 20);
	v->setSpacing(10);
	auto *h1 = new QLabel(T("Chat du direct"));
	h1->setObjectName("h1");
	v->addWidget(h1);

	auto *form = new QFormLayout;
	auto field = [&](const QString &label, QString *value, const QString &hint, bool secret) {
		auto *e = new QLineEdit(*value);
		e->setPlaceholderText(hint);
		if (secret)
			e->setEchoMode(QLineEdit::Password);
		connect(e, &QLineEdit::textEdited, this, [this, value](const QString &t) {
			*value = t.trimmed();
			m_chat->saveSettings();
		});
		form->addRow(label, e);
	};
	field(T("Vidéo YouTube"), &m_chat->youtubeVideo, T("Lien du direct (youtube.com/live/…)"), false);
	field(T("Clé API YouTube"), &m_chat->youtubeKey, T("Clé gratuite : console.cloud.google.com › YouTube Data API v3"), true);
	field(T("Vidéo Facebook"), &m_chat->facebookVideo, T("Numéro de la vidéo en direct"), false);
	field(T("Jeton Facebook"), &m_chat->facebookToken, T("Jeton de la page (Meta for Developers)"), true);
	v->addLayout(form);

	auto *row = new QHBoxLayout;
	m_go = new QPushButton;
	m_go->setObjectName("pill");
	connect(m_go, &QPushButton::clicked, this, [this] { m_chat->running() ? m_chat->stop() : m_chat->start(); });
	row->addWidget(m_go);
	m_status = new QLabel;
	m_status->setObjectName("muted");
	m_status->setWordWrap(true);
	row->addWidget(m_status, 1);
	v->addLayout(row);

	m_list = new QListWidget;
	m_list->setWordWrap(true);
	connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { showOnAir(m_list->row(it)); });
	v->addWidget(m_list, 1);

	auto *actions = new QHBoxLayout;
	auto *help = new QLabel(T("Double-clic sur un message : il s'affiche à l'écran."));
	help->setObjectName("muted");
	actions->addWidget(help, 1);
	auto *show = new QPushButton(T("Afficher à l'écran"));
	show->setObjectName("pill");
	connect(show, &QPushButton::clicked, this, [this] { showOnAir(m_list->currentRow()); });
	actions->addWidget(show);
	m_hide = new QPushButton(T("Retirer"));
	m_hide->setObjectName("pill");
	connect(m_hide, &QPushButton::clicked, this, [this] {
		const int g = chatGraphic();
		if (g >= 0)
			m_h->setOnAir(g, false);
	});
	actions->addWidget(m_hide);
	v->addLayout(actions);

	connect(m_chat, &LiveChat::changed, this, &ChatDialog::refresh);
	refresh();
}

int ChatDialog::chatGraphic() const
{
	for (int i = 0; i < m_h->graphics().size(); ++i)
		if (m_h->graphics()[i].kind == GraphicKind::NameBar && m_h->graphics()[i].tag.startsWith(kChatTag))
			return i;
	return -1;
}

void ChatDialog::showOnAir(int row)
{
	if (row < 0 || row >= m_chat->messages().size())
		return;
	const LiveChat::Message &m = m_chat->messages()[row];
	int g = chatGraphic();
	if (g < 0) {
		Graphic gr;
		gr.kind = GraphicKind::NameBar;
		gr.tag = kChatTag;
		g = m_h->add(gr);
	}
	Graphic gr = m_h->graphics()[g];
	gr.title = m.author;
	gr.text = m.text.left(140);
	gr.tag = QString(kChatTag) + " · " + m.platform;
	m_h->update(g, gr);
	m_h->setOnAir(g, true);
}

void ChatDialog::refresh()
{
	m_go->setText(m_chat->running() ? T("Arrêter") : T("Lire le chat"));
	m_status->setText(m_chat->status());
	const auto &list = m_chat->messages();
	const bool atEnd = m_list->count() == 0 || m_list->currentRow() < 0 || m_list->currentRow() == m_list->count() - 1;
	for (int i = m_list->count(); i < list.size(); ++i) {
		const auto &m = list[i];
		m_list->addItem(QString("%1  ·  %2\n%3").arg(m.author, m.platform, m.text));
	}
	if (atEnd)
		m_list->scrollToBottom();
}
