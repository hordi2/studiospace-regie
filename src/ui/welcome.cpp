#include "welcome.h"
#include "i18n.h"
#include "theme.h"
#include "core/appsettings.h"
#include "core/broadcaster.h"
#include "core/modes.h"
#include "core/vertical.h"
#include <QButtonGroup>
#include <QCoreApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

static QLabel *wl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

bool WelcomeWizard::needed()
{
	return !appsettings::get("assistant/termine", false).toBool();
}

WelcomeWizard::WelcomeWizard(Modes *modes, Vertical *vertical, Broadcaster *broadcaster, QWidget *parent)
	: QDialog(parent), m_modes(modes), m_vertical(vertical), m_broadcaster(broadcaster)
{
	setWindowTitle(T("Bienvenue dans StudioSpace"));
	setStyleSheet(theme::styleSheet() + R"(
QDialog { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #070B24, stop:0.6 #0B1440, stop:1 #13246B); }
QLabel#h1 { font-family: "Sora"; font-size: 30px; font-weight: 300; color: white; }
QLabel#lead { font-size: 15px; color: #C9D3FF; }
QLabel#dots { color: #7EA6FF; font-size: 18px; letter-spacing: 6px; }
QPushButton#choice { background: rgba(13,24,70,0.85); border: 1px solid rgba(126,166,255,0.35); border-radius: 16px; padding: 16px 18px; text-align: left; font-size: 14px; color: white; }
QPushButton#choice:hover { border-color: #7EA6FF; }
QPushButton#choice:checked { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1A5BFF, stop:1 #3B7BFF); border-color: #7EA6FF; }
QPushButton#ghost { background: transparent; border: none; color: rgba(255,255,255,0.65); padding: 10px 14px; font-weight: 600; }
QPushButton#ghost:hover { color: white; }
QCheckBox { color: white; font-size: 14px; }
)");
	setFixedSize(960, 600);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(44, 34, 44, 28);
	root->setSpacing(18);
	auto *logo = new QLabel;
	logo->setPixmap(QPixmap(":/images/logo_bleu_texteblanc_capsule.png").scaledToHeight(34, Qt::SmoothTransformation));
	root->addWidget(logo);
	m_pages = new QStackedWidget;
	root->addWidget(m_pages, 1);

	const auto page = [this](const QString &title, const QString &lead) {
		auto *w = new QWidget;
		auto *v = new QVBoxLayout(w);
		v->setContentsMargins(0, 0, 0, 0);
		v->setSpacing(14);
		v->addWidget(wl(title, "h1"));
		v->addWidget(wl(lead, "lead"));
		m_pages->addWidget(w);
		return v;
	};
	const auto choice = [](const QString &title, const QString &sub) {
		auto *b = new QPushButton(sub.isEmpty() ? title : title + "\n" + sub);
		b->setObjectName("choice");
		b->setCheckable(true);
		b->setCursor(Qt::PointingHandCursor);
		b->setMinimumHeight(sub.isEmpty() ? 54 : 74);
		return b;
	};

	// 1. Language.
	{
		auto *v = page(T("Bienvenue dans <b>StudioSpace</b>"),
			       T("La régie pour vos directs, cultes, podcasts et événements. Quatre questions et c'est prêt. "
				 "Dans quelle langue voulez-vous travailler ?"));
		auto *row = new QHBoxLayout;
		auto *group = new QButtonGroup(this);
		const QList<QPair<QString, QString>> langs = {{"fr", "Français"}, {"en", "English"}, {"es", "Español"}};
		for (int i = 0; i < langs.size(); ++i) {
			auto *b = choice(langs[i].second, QString());
			b->setChecked(i18n::language() == langs[i].first);
			group->addButton(b, i);
			row->addWidget(b);
			const QString code = langs[i].first;
			connect(b, &QPushButton::clicked, this, [code] {
				i18n::setLanguage(code);
				appsettings::set("langue", code);
			});
		}
		v->addLayout(row);
		v->addWidget(wl(T("Vous pourrez la changer plus tard dans les Réglages (touche ,)."), "muted"));
		v->addStretch();
	}
	// 2. Kind of show.
	{
		auto *v = page(T("Qu'allez-vous <b>produire</b> ?"),
			       T("La régie se règle pour vous : transitions, habillage, réalisateur automatique, sous-titres. "
				 "Tout reste modifiable."));
		auto *grid = new QGridLayout;
		grid->setSpacing(10);
		auto *group = new QButtonGroup(this);
		int n = 0;
		for (int i = 0; i < modes->list().size(); ++i) {
			const Mode &m = modes->list()[i];
			if (!m.builtin)
				continue;
			auto *b = choice(T(m.name.toUtf8().constData()), T(m.description.toUtf8().constData()));
			b->setChecked(i == modes->currentIndex());
			group->addButton(b, i);
			grid->addWidget(b, n / 2, n % 2);
			++n;
			connect(b, &QPushButton::clicked, this, [this, i] { m_mode = i; });
		}
		m_mode = modes->currentIndex();
		v->addLayout(grid);
		v->addStretch();
	}
	// 3. Formats and folder.
	{
		auto *v = page(T("Formats et <b>enregistrements</b>"),
			       T("Le programme est toujours en 16:9 (YouTube, écrans, projection). Vous pouvez produire en même "
				 "temps une image verticale pour les téléphones."));
		auto *vert = new QCheckBox(T("Aussi en vertical 9:16 (TikTok, Reels, Shorts, Statut WhatsApp)"));
		vert->setChecked(vertical->enabled());
		connect(vert, &QCheckBox::toggled, this, [this](bool on) { m_vertical->setEnabled(on); });
		v->addWidget(vert);
		v->addSpacing(10);
		v->addWidget(wl(T("Les enregistrements et les moments forts vont dans ce dossier :"), "lead"));
		auto *row = new QHBoxLayout;
		auto *folder = wl(QDir::toNativeSeparators(broadcaster->recordFolder()), "code");
		auto *pick = new QPushButton(T("Changer…"));
		pick->setObjectName("pill");
		connect(pick, &QPushButton::clicked, this, [this, folder] {
			const QString d = QFileDialog::getExistingDirectory(this, T("Dossier des enregistrements"),
									     m_broadcaster->recordFolder());
			if (!d.isEmpty()) {
				m_broadcaster->setRecordFolder(d);
				folder->setText(QDir::toNativeSeparators(d));
				emit m_broadcaster->stateChanged();
			}
		});
		row->addWidget(folder, 1);
		row->addWidget(pick);
		v->addLayout(row);
		v->addStretch();
	}
	// 4. First camera.
	{
		auto *v = page(T("Votre première <b>caméra</b>"),
			       T("Une webcam, une caméra HDMI par carte de capture, un téléphone par QR code, une caméra NDI ou "
				 "PTZ, l'image d'OBS ou de vMix : tout s'ajoute avec « Ajouter une source » (touche A)."));
		auto *row = new QHBoxLayout;
		auto *now = choice(T("Ajouter une caméra maintenant"), T("La fenêtre des sources s'ouvre avec la régie."));
		auto *later = choice(T("Plus tard"), T("Je découvre d'abord la régie."));
		now->setCheckable(false);
		later->setCheckable(false);
		connect(now, &QPushButton::clicked, this, [this] { finish(true); });
		connect(later, &QPushButton::clicked, this, [this] { finish(false); });
		row->addWidget(now);
		row->addWidget(later);
		v->addLayout(row);
		v->addWidget(wl(T("Raccourcis utiles : 1 à 9 choisir un plan · Espace couper · Entrée transition · M moment fort · "
				  "R enregistrer · D diffuser · H habillage · F montage."),
				"muted"));
		v->addStretch();
	}

	auto *foot = new QHBoxLayout;
	auto *skip = new QPushButton(T("Passer"));
	skip->setObjectName("ghost");
	connect(skip, &QPushButton::clicked, this, [this] { finish(false); });
	m_dots = wl(QString(), "dots");
	m_back = new QPushButton(T("Retour"));
	m_back->setObjectName("ghost");
	m_next = new QPushButton(T("Continuer"));
	m_next->setObjectName("pill");
	m_next->setMinimumWidth(140);
	m_next->setStyleSheet("QPushButton { background: #1A5BFF; border: none; color: white; }");
	connect(m_back, &QPushButton::clicked, this, [this] { go(m_pages->currentIndex() - 1); });
	connect(m_next, &QPushButton::clicked, this, [this] { go(m_pages->currentIndex() + 1); });
	foot->addWidget(skip);
	foot->addStretch();
	foot->addWidget(m_dots);
	foot->addStretch();
	foot->addWidget(m_back);
	foot->addWidget(m_next);
	root->addLayout(foot);
	go(0);
}

void WelcomeWizard::go(int step)
{
	step = std::clamp(step, 0, m_pages->count() - 1);
	if (step == 2 && m_pages->currentIndex() == 1 && m_mode != m_modes->currentIndex())
		m_modes->apply(m_mode);
	m_pages->setCurrentIndex(step);
	m_back->setVisible(step > 0);
	m_next->setVisible(step < m_pages->count() - 1);
	QString d;
	for (int i = 0; i < m_pages->count(); ++i)
		d += i == step ? QStringLiteral("●") : QStringLiteral("○");
	m_dots->setText(d);
}

void WelcomeWizard::finish(bool addCamera)
{
	if (m_mode != m_modes->currentIndex())
		m_modes->apply(m_mode);
	m_addCamera = addCamera;
	appsettings::set("assistant/termine", true);
	accept();
}

int WelcomeWizard::captureSteps(const QString &dir)
{
	QDir().mkpath(dir);
	show();
	for (int i = 0; i < m_pages->count(); ++i) {
		go(i);
		for (int k = 0; k < 10; ++k)
			QCoreApplication::processEvents();
		grab().save(QString("%1/assistant_%2.png").arg(dir).arg(i + 1));
	}
	return 0;
}

namespace updates {

QString build()
{
#ifdef STUDIOSPACE_BUILD
	return QStringLiteral(STUDIOSPACE_BUILD);
#else
	return QStringLiteral("dev");
#endif
}

QString downloadPage()
{
	return QStringLiteral("https://github.com/hordi2/studiospace-telechargements/releases/tag/derniere-version");
}

void check(QObject *context, std::function<void(const QString &)> newer)
{
	const QString url = qEnvironmentVariable(
		"STUDIOSPACE_VERSION_URL",
		"https://github.com/hordi2/studiospace-telechargements/releases/download/derniere-version/version.json");
	if (build() == "dev" && !qEnvironmentVariableIsSet("STUDIOSPACE_VERSION_URL"))
		return; // a local build has nothing to compare with
	auto *net = new QNetworkAccessManager(context);
	QNetworkRequest req{QUrl(url)};
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setTransferTimeout(15000);
	QNetworkReply *r = net->get(req);
	QObject::connect(r, &QNetworkReply::finished, context, [r, net, newer] {
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		r->deleteLater();
		net->deleteLater();
		const QString published = o["build"].toString();
		if (!published.isEmpty() && published != build())
			newer(o["date"].toString());
	});
}

} // namespace updates
