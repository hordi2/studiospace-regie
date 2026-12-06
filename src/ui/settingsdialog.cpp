#include "settingsdialog.h"
#include "i18n.h"
#include "core/appsettings.h"
#include "core/engine.h"
#include "theme.h"
#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

static QLabel *slbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

SettingsDialog::SettingsDialog(Engine *engine, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(T("Réglages"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QComboBox, QSpinBox { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QLabel#formLabel { color: #8A95C9; font-size: 12px; }
QLabel#key { background: #070B24; border: 1px solid rgba(126,166,255,0.45); border-radius: 8px; padding: 3px 9px; font-weight: 700; font-family: "Sora"; }
QLabel#restart { color: #FFD60A; font-size: 12px; }
)");
	resize(980, 620);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	root->addWidget(slbl(T("<b>Réglages</b>"), "h1"));

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);

	// Left: general settings.
	auto *card = new QFrame;
	card->setObjectName("card");
	auto *cv = new QVBoxLayout(card);
	cv->setContentsMargins(20, 16, 20, 16);
	cv->setSpacing(10);
	cv->addWidget(slbl(T("GÉNÉRAL"), "eyebrow"));
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(14);
	form->setVerticalSpacing(10);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

	auto *restart = slbl("", "restart");
	restart->setWordWrap(true);
	auto needRestart = [restart] { restart->setText(T("Ce réglage s'appliquera au prochain démarrage de StudioSpace.")); };

	auto *lang = new QComboBox;
	lang->addItem(T("Français"), "fr");
	lang->addItem(T("English"), "en");
	lang->addItem(T("Español"), "es");
	lang->setCurrentIndex(std::max(0, lang->findData(appsettings::get("langue", "fr"))));
	connect(lang, &QComboBox::currentIndexChanged, this, [lang, needRestart](int) {
		appsettings::set("langue", lang->currentData());
		needRestart();
	});
	form->addRow(slbl(T("Langue"), "formLabel"), lang);

	auto *format = new QComboBox;
	const QVector<QPair<QString, QSize>> formats = {{"720p · 1280×720", {1280, 720}},
						     {T("1080p · 1920×1080 (conseillé)"), {1920, 1080}},
						     {"1440p · 2560×1440", {2560, 1440}},
						     {"4K · 3840×2160", {3840, 2160}},
						     {T("8K · 7680×4320 (très gros ordinateur)"), {7680, 4320}}};
	const QSize cur(int(engine->settings().width), int(engine->settings().height));
	for (const auto &f : formats)
		format->addItem(f.first, f.second);
	format->setCurrentIndex(std::max(0, format->findData(appsettings::get("video/format", cur).toSize())));
	connect(format, &QComboBox::currentIndexChanged, this, [format, needRestart](int) {
		appsettings::set("video/format", format->currentData());
		needRestart();
	});
	form->addRow(slbl(T("Format de l'image"), "formLabel"), format);

	auto *fps = new QComboBox;
	for (int f : {25, 30, 50, 60})
		fps->addItem(QString(T("%1 images/s")).arg(f), f);
	fps->setCurrentIndex(std::max(0, fps->findData(appsettings::get("video/fps", engine->settings().fps).toInt())));
	connect(fps, &QComboBox::currentIndexChanged, this, [fps, needRestart](int) {
		appsettings::set("video/fps", fps->currentData());
		needRestart();
	});
	form->addRow(slbl(T("Fluidité"), "formLabel"), fps);

	auto *hdr = new QComboBox;
	hdr->addItem(T("SDR, image classique (conseillé)"), QString());
	hdr->addItem(T("HDR HLG (télé, YouTube)"), QString("hlg"));
	hdr->addItem(T("HDR PQ / HDR10"), QString("pq"));
	hdr->setCurrentIndex(std::max(0, hdr->findData(appsettings::get("video/hdr", "").toString())));
	hdr->setToolTip(T("HDR : enregistrement et YouTube en HEVC 10 bits. Les autres plateformes reçoivent une copie SDR. "
			  "Demande un encodeur HEVC matériel (Mac Apple Silicon, NVIDIA, AMD ou Intel récents) et des caméras HDR."));
	connect(hdr, &QComboBox::currentIndexChanged, this, [hdr, needRestart](int) {
		appsettings::set("video/hdr", hdr->currentData());
		needRestart();
	});
	form->addRow(slbl(T("Plage dynamique"), "formLabel"), hdr);

	auto *port = new QSpinBox;
	port->setRange(1024, 65535);
	port->setValue(appsettings::get("telephone/port", 9000).toInt());
	connect(port, &QSpinBox::valueChanged, this, [](int v) { appsettings::set("telephone/port", v); });
	form->addRow(slbl(T("Port des téléphones"), "formLabel"), port);
	cv->addLayout(form);
	auto *portHelp = slbl(T("Les nouveaux téléphones ajoutés enverront leur image sur ce port (SRT)."), "muted");
	portHelp->setWordWrap(true);
	cv->addWidget(portHelp);
	cv->addWidget(restart);
	cv->addStretch();
	auto *open = new QPushButton(T("Ouvrir le dossier des réglages et projets"));
	open->setObjectName("pill");
	connect(open, &QPushButton::clicked, this,
		[] { QDesktopServices::openUrl(QUrl::fromLocalFile(appsettings::folder())); });
	cv->addWidget(open, 0, Qt::AlignLeft);
	cols->addWidget(card, 1);

	// Right: keyboard shortcuts.
	auto *keys = new QFrame;
	keys->setObjectName("card");
	auto *kv = new QVBoxLayout(keys);
	kv->setContentsMargins(20, 16, 20, 16);
	kv->setSpacing(8);
	kv->addWidget(slbl(T("RACCOURCIS CLAVIER"), "eyebrow"));
	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(12);
	grid->setVerticalSpacing(7);
	const QVector<QPair<QString, QString>> list = {
		{"1 … 9", T("Mettre un plan en aperçu")}, {T("Espace"), T("Couper")},
		{T("Entrée"), T("Transition automatique")},  {"M / X", T("Moment fort / À couper")},
		{"A", T("Ajouter une source")},           {"K", T("Composer un plan")},
		{"V", T("Cadrer la vue en aperçu")},      {"C", T("Console audio")},
		{"H", T("Studio d'habillage")},           {"D", T("Diffusion")},
		{"R", T("Enregistrer")},                  {"W", T("Multiview")},
		{"O", T("Modes")},                        {", ", T("Réglages")},
		{"U", T("Réalisateur auto")},             {"S", T("Sous-titres")}};
	for (int i = 0; i < list.size(); ++i) {
		grid->addWidget(slbl(list[i].first, "key"), i, 0, Qt::AlignLeft);
		grid->addWidget(slbl(list[i].second, "muted"), i, 1);
	}
	grid->setColumnStretch(1, 1);
	kv->addLayout(grid);
	kv->addStretch();
	cols->addWidget(keys, 1);
	root->addLayout(cols, 1);

	auto *foot = new QHBoxLayout;
	foot->addWidget(slbl(QString(T("StudioSpace %1 · moteur %2")).arg(QApplication::applicationVersion(), engine->graphicsName()),
			     "muted"));
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);
}
