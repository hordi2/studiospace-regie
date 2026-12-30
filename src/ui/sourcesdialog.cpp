#include "sourcesdialog.h"
#include "sourceicon.h"
#include "addsourcedialog.h"
#include "filtersdialog.h"
#include "i18n.h"
#include "sceneeditor.h"
#include "sourcetunedialog.h"
#include "theme.h"
#include "core/studio.h"
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

static const char *kStyle = R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#hint { color: #8E9AC8; font-size: 12px; }
QLineEdit { background: #0D1846; border: 1px solid rgba(126,166,255,0.35); border-radius: 12px; padding: 7px 12px; }
QListWidget { background: #0D1846; border: none; border-radius: 16px; padding: 8px; outline: none; }
QListWidget::item { border-radius: 10px; padding: 9px 10px; margin: 1px 0; }
QListWidget::item:selected { background: #1A5BFF; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 13px; padding: 9px 16px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 13px; padding: 8px 14px; }
)";

SourcesDialog::SourcesDialog(Studio *studio, QWidget *parent) : QDialog(parent), m_studio(studio)
{
	setWindowTitle(T("Sources"));
	setStyleSheet(theme::styleSheet() + kStyle);
	resize(760, 640);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(10);
	auto *h1 = new QLabel(T("Sources"));
	h1->setObjectName("h1");
	root->addWidget(h1);
	auto *hint = new QLabel(T("Tout ce qui est branché : caméras, téléphones, invités, écrans, vidéos, photos, liens, sons. "
				  "Une source ne passe à l'image que dans une scène : ouvrez une scène et glissez-la dedans, "
				  "aussi souvent que vous voulez."));
	hint->setObjectName("hint");
	hint->setWordWrap(true);
	root->addWidget(hint);
	m_filter = new QLineEdit;
	m_filter->setPlaceholderText(T("Chercher une source"));
	root->addWidget(m_filter);
	m_list = new QListWidget;
	m_list->setIconSize(QSize(28, 28));
	root->addWidget(m_list, 1);
	auto *row = new QHBoxLayout;
	auto *add = new QPushButton(T("＋  Ajouter une source"));
	add->setObjectName("primary");
	auto *scene = new QPushButton(T("Nouvelle scène avec"));
	scene->setObjectName("ghost");
	auto *ren = new QPushButton(T("Renommer"));
	ren->setObjectName("ghost");
	auto *tune = new QPushButton(T("Réglages"));
	tune->setObjectName("ghost");
	auto *filt = new QPushButton(T("Filtres"));
	filt->setObjectName("ghost");
	auto *del = new QPushButton(T("Supprimer"));
	del->setObjectName("ghost");
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("ghost");
	for (QPushButton *b : {add, scene, ren, tune, filt, del})
		row->addWidget(b);
	row->addStretch();
	row->addWidget(close);
	root->addLayout(row);

	connect(m_filter, &QLineEdit::textChanged, this, &SourcesDialog::refresh);
	connect(studio, &Studio::libraryChanged, this, &SourcesDialog::refresh);
	connect(studio, &Studio::sceneChanged, this, &SourcesDialog::refresh);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(add, &QPushButton::clicked, this, [this] {
		AddSourceDialog dlg(m_studio, this);
		dlg.exec();
		refresh();
	});
	connect(scene, &QPushButton::clicked, this, [this] {
		obs_source_t *src = current();
		if (!src)
			return;
		const int i = m_studio->addScene(QString::fromUtf8(obs_source_get_name(src)));
		m_studio->addToScene(i, src);
		emit editScene(i);
	});
	connect(ren, &QPushButton::clicked, this, [this] {
		obs_source_t *src = current();
		if (!src)
			return;
		bool ok = false;
		const QString n = QInputDialog::getText(this, T("Renommer la source"), T("Nom"), QLineEdit::Normal,
							QString::fromUtf8(obs_source_get_name(src)), &ok)
					  .trimmed();
		if (!ok || n.isEmpty())
			return;
		obs_source_t *other = obs_get_source_by_name(n.toUtf8().constData());
		if (other && other != src) {
			obs_source_release(other);
			QMessageBox::information(this, T("Renommer la source"), T("Une autre source porte déjà ce nom."));
			return;
		}
		obs_source_release(other);
		obs_source_set_name(src, n.toUtf8().constData());
		emit m_studio->layoutChanged(); // saved with the project
		refresh();
	});
	connect(tune, &QPushButton::clicked, this, [this] {
		if (obs_source_t *src = current()) {
			SourceTuneDialog dlg(src, this);
			dlg.exec();
		}
	});
	connect(filt, &QPushButton::clicked, this, [this] {
		if (obs_source_t *src = current()) {
			FiltersDialog dlg(src, this);
			dlg.exec();
		}
	});
	connect(del, &QPushButton::clicked, this, [this] {
		obs_source_t *src = current();
		if (!src)
			return;
		const int used = m_studio->scenesUsing(src);
		const QString name = QString::fromUtf8(obs_source_get_name(src));
		const QString q = used ? QString(T("« %1 » est dans %2 scène(s). La supprimer la retire aussi de ces scènes.")).arg(name).arg(used)
				       : QString(T("Supprimer « %1 » ?")).arg(name);
		if (QMessageBox::question(this, T("Supprimer la source"), q) != QMessageBox::Yes)
			return;
		m_studio->removeFromLibrary(src);
	});
	refresh();
}

obs_source_t *SourcesDialog::current() const
{
	QListWidgetItem *it = m_list->currentItem();
	if (!it)
		return nullptr;
	const QString name = it->data(Qt::UserRole).toString();
	for (obs_source_t *s : m_studio->library())
		if (QString::fromUtf8(obs_source_get_name(s)) == name)
			return s;
	return nullptr;
}

void SourcesDialog::refresh()
{
	const QString keep = m_list->currentItem() ? m_list->currentItem()->data(Qt::UserRole).toString() : QString();
	m_list->clear();
	const QString f = m_filter->text().trimmed();
	for (obs_source_t *src : m_studio->library()) {
		const QString name = QString::fromUtf8(obs_source_get_name(src));
		if (!f.isEmpty() && !name.contains(f, Qt::CaseInsensitive))
			continue;
		QString glyph;
		const QString kind = sourceKind(src, &glyph);
		const int used = m_studio->scenesUsing(src);
		auto *it = new QListWidgetItem(srcicon::icon(src, 28), QString("%1\n%2 · %3").arg(name, kind,
								      used ? QString(T("dans %1 scène(s)")).arg(used) : T("dans aucune scène")));
		it->setData(Qt::UserRole, name);
		m_list->addItem(it);
		if (name == keep)
			m_list->setCurrentItem(it);
	}
}
