#include "scriptsdialog.h"
#include "core/scripts.h"
#include "i18n.h"
#include "theme.h"
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

ScriptsDialog::ScriptsDialog(ScriptHost *host, QWidget *parent) : QDialog(parent), m_host(host)
{
	setWindowTitle(T("Scripts"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#muted { color: #8A95C9; font-size: 12px; }
QListWidget { background: #0D1846; border-radius: 14px; border: 0; padding: 6px; font-size: 14px; }
QListWidget::item { padding: 8px; }
QPlainTextEdit { background: #050818; border-radius: 12px; border: 0; color: #9FB4FF; font-family: monospace; font-size: 12px; }
)");
	resize(620, 640);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(24, 20, 24, 20);
	v->setSpacing(10);
	auto *h1 = new QLabel(T("Scripts"));
	h1->setObjectName("h1");
	v->addWidget(h1);
	auto *help = new QLabel(T("Un script fait travailler la régie toute seule : compte à rebours, tour des caméras, "
				  "graphique à une heure donnée… Cochez pour le lancer. Les scripts sont des fichiers "
				  ".js (JavaScript) avec l'objet « regie »."));
	help->setObjectName("muted");
	help->setWordWrap(true);
	v->addWidget(help);
	m_list = new QListWidget;
	connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
		m_host->setOn(it->text(), it->checkState() == Qt::Checked);
	});
	v->addWidget(m_list, 1);
	auto *row = new QHBoxLayout;
	auto *open = new QPushButton(T("Ouvrir le dossier"));
	open->setObjectName("pill");
	connect(open, &QPushButton::clicked, this,
		[] { QDesktopServices::openUrl(QUrl::fromLocalFile(ScriptHost::folder())); });
	auto *add = new QPushButton(T("Nouveau script"));
	add->setObjectName("pill");
	connect(add, &QPushButton::clicked, this, [this] {
		bool ok = false;
		QString name = QInputDialog::getText(this, T("Nouveau script"), T("Nom du script :"), QLineEdit::Normal,
						     T("mon-script"), &ok)
				       .trimmed();
		if (!ok || name.isEmpty())
			return;
		name.replace('/', '-');
		if (!name.endsWith(".js"))
			name += ".js";
		QFile f(ScriptHost::folder() + "/" + name);
		if (!f.exists() && f.open(QIODevice::WriteOnly))
			f.write("// regie.plans(), regie.plan(n), regie.cut(), regie.enchainer(), regie.choisir(n)\n"
				"// regie.afficher(n), regie.retirer(n), regie.texte(n, \"…\"), regie.nouveauTexte(\"…\")\n"
				"// regie.enregistrer(true), regie.marqueur(), regie.enDirect()\n"
				"// regie.chaque(ms, fn), regie.dans(ms, fn), regie.quandProgramme(fn), regie.quandDirect(fn)\n"
				"regie.log(\"bonjour\");\n");
		f.close();
		QDesktopServices::openUrl(QUrl::fromLocalFile(f.fileName()));
		refresh();
	});
	auto *reload = new QPushButton(T("Relancer"));
	reload->setObjectName("pill");
	reload->setToolTip(T("Après avoir modifié un script"));
	connect(reload, &QPushButton::clicked, this, [this] {
		m_host->reload();
		refresh();
	});
	row->addWidget(open);
	row->addWidget(add);
	row->addWidget(reload);
	row->addStretch();
	v->addLayout(row);
	m_log = new QPlainTextEdit;
	m_log->setReadOnly(true);
	m_log->setMaximumHeight(180);
	m_log->setPlainText(m_host->logLines().join('\n'));
	connect(m_host, &ScriptHost::logged, m_log, &QPlainTextEdit::appendPlainText);
	v->addWidget(m_log);
	refresh();
}

void ScriptsDialog::refresh()
{
	const QSignalBlocker block(m_list);
	m_list->clear();
	for (const QString &f : m_host->files()) {
		auto *it = new QListWidgetItem(f, m_list);
		it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
		it->setCheckState(m_host->isOn(f) ? Qt::Checked : Qt::Unchecked);
	}
}
