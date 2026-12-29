#include "updater.h"
#include "i18n.h"
#include "theme.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

namespace updates {

namespace {

QString versionUrl()
{
	return qEnvironmentVariable(
		"STUDIOSPACE_VERSION_URL",
		"https://github.com/hordi2/studiospace-telechargements/releases/download/derniere-version/version.json");
}

// "mac" or "windows": the key in version.json and the archive's name.
QString platformKey()
{
#if defined(Q_OS_MACOS)
	return QStringLiteral("mac");
#elif defined(Q_OS_WIN)
	return QStringLiteral("windows");
#else
	return QString();
#endif
}

QString archiveName()
{
#if defined(Q_OS_MACOS)
	return QStringLiteral("StudioSpace-Mac.zip");
#else
	return QStringLiteral("StudioSpace-Windows.zip");
#endif
}

// What gets replaced: StudioSpace.app on a Mac, the StudioSpace folder on Windows.
QString installTarget()
{
	QDir d(QCoreApplication::applicationDirPath());
#if defined(Q_OS_MACOS)
	d.cdUp(); // Contents
	d.cdUp(); // StudioSpace.app
#endif
	return d.absolutePath();
}

QString workFolder(const QString &build)
{
	return QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/StudioSpace-mise-a-jour/" + build;
}

bool writable(const QString &dir)
{
	QFile probe(dir + "/.studiospace-ecriture");
	if (!probe.open(QIODevice::WriteOnly))
		return false;
	probe.close();
	probe.remove();
	return true;
}

QString shQuote(QString s)
{
	return "'" + s.replace("'", "'\\''") + "'";
}

QString psQuote(QString s)
{
	return "'" + s.replace("'", "''") + "'";
}

// Writes the little script that waits for the app to close, swaps the files
// and opens the new version. Returns false (and *err) when it cannot start.
bool startSwap(const QString &unpacked, const QString &work, QString *err)
{
	const QString target = installTarget();
	const qint64 pid = QCoreApplication::applicationPid();
	const QString log = work + "/journal.txt";
#if defined(Q_OS_MACOS)
	const QString fresh = unpacked + "/StudioSpace.app";
	const QString script = work + "/installer.sh";
	QFile f(script);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		*err = T("Impossible d'écrire le script d'installation.");
		return false;
	}
	QTextStream s(&f);
	s << "#!/bin/sh\n"
	  << "exec >" << shQuote(log) << " 2>&1\n"
	  << "OLD=" << shQuote(target) << "\nNEW=" << shQuote(fresh) << "\nBAK=\"$OLD.ancienne\"\n"
	  << "i=0; while kill -0 " << pid << " 2>/dev/null && [ $i -lt 240 ]; do sleep 0.5; i=$((i+1)); done\n"
	  << "rm -rf \"$BAK\"\n"
	  << "if mv \"$OLD\" \"$BAK\" && mv \"$NEW\" \"$OLD\"; then\n"
	  << "  echo installee; rm -rf \"$BAK\"\n"
	  << "else\n"
	  << "  echo echec; [ -d \"$OLD\" ] || mv \"$BAK\" \"$OLD\"\n"
	  << "fi\n"
	  << "xattr -dr com.apple.quarantine \"$OLD\" 2>/dev/null\n"
	  << "open \"$OLD\"\n";
	f.close();
	f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
	if (!QProcess::startDetached("/bin/sh", {script})) {
		*err = T("Impossible de lancer l'installation.");
		return false;
	}
	return true;
#elif defined(Q_OS_WIN)
	const QString fresh = unpacked + "/StudioSpace";
	const QString script = work + "/installer.ps1";
	QFile f(script);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		*err = T("Impossible d'écrire le script d'installation.");
		return false;
	}
	// UTF-8 with a BOM, so PowerShell reads accented folder names correctly.
	f.write("\xEF\xBB\xBF");
	QTextStream s(&f);
	const QString src = QDir::toNativeSeparators(fresh), dst = QDir::toNativeSeparators(target);
	s << "$ErrorActionPreference = 'Continue'\r\n"
	  << "Start-Transcript -Path " << psQuote(QDir::toNativeSeparators(log)) << " -Force | Out-Null\r\n"
	  << "Wait-Process -Id " << pid << " -Timeout 120 -ErrorAction SilentlyContinue\r\n"
	  << "Start-Sleep -Milliseconds 800\r\n"
	  << "$ok = $false\r\n"
	  << "for ($i = 0; $i -lt 10 -and -not $ok; $i++) {\r\n"
	  << "  robocopy " << psQuote(src) << " " << psQuote(dst) << " /E /R:3 /W:1 /NP /NFL /NDL | Out-Null\r\n"
	  << "  if ($LASTEXITCODE -lt 8) { $ok = $true } else { Start-Sleep -Seconds 2 }\r\n"
	  << "}\r\n"
	  << "if ($ok) { 'installee' } else { 'echec' }\r\n"
	  << "Start-Process -FilePath " << psQuote(dst + "\\StudioSpace.exe") << "\r\n"
	  << "Stop-Transcript | Out-Null\r\n";
	f.close();
	QProcess p;
	p.setProgram("powershell.exe");
	p.setArguments({"-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File",
			QDir::toNativeSeparators(script)});
	p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
		a->flags |= 0x08000000; // CREATE_NO_WINDOW
	});
	if (!p.startDetached()) {
		*err = T("Impossible de lancer l'installation.");
		return false;
	}
	return true;
#else
	Q_UNUSED(unpacked);
	Q_UNUSED(work);
	Q_UNUSED(target);
	Q_UNUSED(pid);
	Q_UNUSED(log);
	*err = T("La mise à jour automatique n'existe que sur Mac et Windows.");
	return false;
#endif
}

// Unpacks the archive with the system's own tool (ditto on a Mac, tar on Windows 10/11).
bool unpack(const QString &zip, const QString &dest, QString *err)
{
	QDir(dest).removeRecursively();
	QDir().mkpath(dest);
	auto run = [](const QString &program, const QStringList &args) {
		QProcess p;
		p.start(program, args);
		return p.waitForFinished(10 * 60 * 1000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
	};
#if defined(Q_OS_MACOS)
	bool done = run("/usr/bin/ditto", {"-x", "-k", zip, dest});
	const bool ok = done && QFileInfo::exists(dest + "/StudioSpace.app/Contents/MacOS/StudioSpace");
#else
	bool done = run("tar", {"-xf", zip, "-C", dest});
#if defined(Q_OS_WIN)
	if (!done) // older Windows: PowerShell's Expand-Archive
		done = run("powershell.exe", {"-NoProfile", "-Command",
					      QString("Expand-Archive -LiteralPath %1 -DestinationPath %2 -Force")
						      .arg(psQuote(QDir::toNativeSeparators(zip)),
							   psQuote(QDir::toNativeSeparators(dest)))});
#endif
	const bool ok = done && QFileInfo::exists(dest + "/StudioSpace/StudioSpace.exe");
#endif
	if (!done)
		*err = T("Impossible de décompresser la nouvelle version.");
	else if (!ok)
		*err = T("L'archive téléchargée ne contient pas StudioSpace.");
	return ok;
}

} // namespace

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
	return QStringLiteral("https://studiospace.me/logiciel/");
}

void check(QObject *context, std::function<void(const Release &)> newer)
{
	if (build() == "dev" && !qEnvironmentVariableIsSet("STUDIOSPACE_VERSION_URL"))
		return; // a local build has nothing to compare with
	auto *net = new QNetworkAccessManager(context);
	const QUrl url(versionUrl());
	QNetworkRequest req{url};
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	req.setTransferTimeout(15000);
	QNetworkReply *r = net->get(req);
	QObject::connect(r, &QNetworkReply::finished, context, [r, net, newer, url] {
		const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
		r->deleteLater();
		net->deleteLater();
		Release rel;
		rel.build = o["build"].toString();
		if (rel.build.isEmpty() || rel.build == build())
			return; // offline, or already up to date
		rel.date = o["date"].toString();
		rel.notes = o["notes"].toString();
		// The archive sits next to version.json, unless version.json names it.
		const QJsonObject mine = o[platformKey()].toObject();
		rel.zip = mine.contains("url") ? QUrl(mine["url"].toString())
					       : url.resolved(QUrl(platformKey().isEmpty() ? QString() : archiveName()));
		rel.sha256 = mine["sha256"].toString().toLower();
		rel.size = qint64(mine["size"].toDouble());
		newer(rel);
	});
}

bool canInstall(QString *why)
{
	QString reason;
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
	reason = T("La mise à jour automatique n'existe que sur Mac et Windows.");
#else
	const QString target = installTarget();
	const QString parent = QFileInfo(target).absolutePath();
	if (build() == "dev" && !qEnvironmentVariableIsSet("STUDIOSPACE_VERSION_URL"))
		reason = T("Cette copie a été compilée à la main : elle ne se met pas à jour seule.");
#if defined(Q_OS_MACOS)
	else if (!target.endsWith(".app"))
		reason = T("StudioSpace ne tourne pas depuis son application.");
	else if (target.contains("/AppTranslocation/") || target.startsWith("/Volumes/"))
		reason = T("Glissez d'abord StudioSpace dans le dossier Applications, puis ouvrez-le depuis là.");
	else if (!writable(parent))
		reason = T("Le dossier de StudioSpace est protégé en écriture.");
#else
	else if (!writable(target))
		reason = T("Le dossier de StudioSpace est protégé en écriture (par exemple Program Files). "
			   "Déplacez le dossier StudioSpace dans Documents ou sur le Bureau.");
	Q_UNUSED(parent);
#endif
#endif
	if (why)
		*why = reason;
	return reason.isEmpty();
}

void showDialog(QWidget *parent, const Release &release, std::function<bool()> busy)
{
	auto *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowTitle(T("Nouvelle version"));
	dlg->setStyleSheet(theme::styleSheet() + QString(R"(
QDialog { background: %1; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLabel#tag { background: #1A5BFF; color: white; border-radius: 10px; padding: 3px 10px; font-size: 11px; font-weight: 700; }
QFrame#notes { background: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.14); border-radius: 12px; }
QProgressBar { background: rgba(255,255,255,0.10); border: none; border-radius: 6px; height: 12px; color: white; text-align: center; font-size: 11px; }
QProgressBar::chunk { background: #1A5BFF; border-radius: 6px; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 15px; padding: 8px 18px; font-weight: 700; color: #fff; }
QPushButton#pillPrimary:disabled { background: #142060; color: #4A5590; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(255,255,255,0.28); border-radius: 15px; padding: 8px 16px; color: rgba(255,255,255,0.8); }
QPushButton#ghost:disabled { color: rgba(255,255,255,0.3); }
)").arg(theme::Night.name()));
	dlg->setMinimumWidth(500);
	auto *v = new QVBoxLayout(dlg);
	v->setContentsMargins(28, 24, 28, 22);
	v->setSpacing(12);

	auto *tag = new QLabel(T("MISE À JOUR"));
	tag->setObjectName("tag");
	v->addWidget(tag, 0, Qt::AlignLeft);
	auto *title = new QLabel(T("Une <b>nouvelle version</b> de StudioSpace est prête"));
	title->setObjectName("h1");
	title->setWordWrap(true);
	v->addWidget(title);
	auto *info = new QLabel(QString(T("Publiée le %1 · vous avez la version %2.")).arg(release.date, build()));
	info->setWordWrap(true);
	info->setObjectName("muted");
	v->addWidget(info);
	if (!release.notes.isEmpty()) {
		auto *box = new QFrame;
		box->setObjectName("notes");
		auto *bv = new QVBoxLayout(box);
		bv->setContentsMargins(14, 10, 14, 10);
		auto *notes = new QLabel(T("Nouveautés") + "\n" + release.notes);
		notes->setWordWrap(true);
		bv->addWidget(notes);
		v->addWidget(box);
	}

	QString why;
	const bool can = canInstall(&why);
	auto *status = new QLabel(can ? T("StudioSpace télécharge la nouvelle version, se ferme quelques secondes "
					  "et se rouvre tout seul. Vos réglages, modes et projets sont gardés.")
				      : why + "\n" + T("Vous pouvez la télécharger depuis la page du logiciel."));
	status->setWordWrap(true);
	v->addWidget(status);
	auto *bar = new QProgressBar;
	bar->setRange(0, 100);
	bar->setTextVisible(true);
	bar->hide();
	v->addWidget(bar);

	auto *row = new QHBoxLayout;
	row->addStretch(1);
	auto *later = new QPushButton(T("Plus tard"));
	later->setObjectName("ghost");
	auto *go = new QPushButton(can ? T("Installer maintenant") : T("Ouvrir la page de téléchargement"));
	go->setObjectName("pillPrimary");
	go->setDefault(true);
	row->addWidget(later);
	row->addWidget(go);
	v->addLayout(row);

	auto *net = new QNetworkAccessManager(dlg);
	auto reply = std::make_shared<QPointer<QNetworkReply>>();
	QObject::connect(later, &QPushButton::clicked, dlg, [dlg, reply] {
		if (*reply)
			(*reply)->abort();
		dlg->reject();
	});

	auto fail = [=](const QString &msg) {
		status->setText(msg + "\n" + T("Vous pouvez réessayer ou la télécharger depuis la page du logiciel."));
		bar->hide();
		go->setEnabled(true);
		go->setText(T("Réessayer"));
		later->setText(T("Fermer"));
	};

	QObject::connect(go, &QPushButton::clicked, dlg, [=] {
		if (!can) {
			QDesktopServices::openUrl(QUrl(downloadPage()));
			dlg->accept();
			return;
		}
		if (busy && busy()) {
			status->setText(T("Le direct ou l'enregistrement est en cours. Arrêtez-les d'abord : "
					  "la mise à jour ferme StudioSpace quelques secondes."));
			return;
		}
		const QString work = workFolder(release.build);
		QDir().mkpath(work);
		const QString zipPath = work + "/" + QFileInfo(release.zip.path()).fileName();
		auto *file = new QSaveFile(zipPath, dlg);
		if (!file->open(QIODevice::WriteOnly)) {
			fail(T("Impossible d'écrire dans le dossier temporaire."));
			return;
		}
		go->setEnabled(false);
		later->setText(T("Annuler"));
		bar->setValue(0);
		bar->show();
		status->setText(T("Téléchargement de la nouvelle version…"));

		QNetworkRequest req{release.zip};
		req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
		req.setTransferTimeout(60000); // without any data for a minute
		QNetworkReply *r = net->get(req);
		*reply = r;
		QObject::connect(r, &QNetworkReply::readyRead, file, [r, file] { file->write(r->readAll()); });
		QObject::connect(r, &QNetworkReply::downloadProgress, bar, [bar, release](qint64 got, qint64 total) {
			if (total <= 0)
				total = release.size;
			if (total > 0) {
				bar->setValue(int(got * 100 / total));
				bar->setFormat(QString("%p %  ·  %1 / %2 Mo").arg(got / 1048576).arg(total / 1048576));
			}
		});
		QObject::connect(r, &QNetworkReply::finished, dlg, [=] {
			r->deleteLater();
			file->write(r->readAll());
			if (r->error() != QNetworkReply::NoError) {
				file->cancelWriting();
				file->deleteLater();
				if (r->error() != QNetworkReply::OperationCanceledError)
					fail(T("Le téléchargement n'a pas abouti. Vérifiez la connexion internet."));
				return;
			}
			if (!file->commit()) {
				file->deleteLater();
				fail(T("Impossible d'écrire dans le dossier temporaire."));
				return;
			}
			file->deleteLater();
			later->setEnabled(false);
			status->setText(T("Vérification de la nouvelle version…"));
			bar->setRange(0, 0);
			QCoreApplication::processEvents();

			QFile zip(zipPath);
			if (release.size > 0 && zip.size() != release.size) {
				fail(T("Le fichier téléchargé est incomplet."));
				later->setEnabled(true);
				return;
			}
			if (!release.sha256.isEmpty() && zip.open(QIODevice::ReadOnly)) {
				QCryptographicHash h(QCryptographicHash::Sha256);
				h.addData(&zip);
				zip.close();
				if (QString::fromLatin1(h.result().toHex()) != release.sha256) {
					zip.remove();
					fail(T("Le fichier téléchargé est abîmé (empreinte différente)."));
					later->setEnabled(true);
					return;
				}
			}
			status->setText(T("Préparation de l'installation…"));
			QCoreApplication::processEvents();
			QString err;
			const QString unpacked = work + "/nouvelle";
			if (!unpack(zipPath, unpacked, &err)) {
				fail(err);
				later->setEnabled(true);
				return;
			}
			// A last check before closing: someone may have started a live meanwhile.
			if (busy && busy()) {
				fail(T("Le direct ou l'enregistrement a démarré entre-temps. Relancez la mise à jour après."));
				later->setEnabled(true);
				return;
			}
			if (!startSwap(unpacked, work, &err)) {
				fail(err);
				later->setEnabled(true);
				return;
			}
			status->setText(T("StudioSpace se ferme et se rouvre dans la nouvelle version…"));
			QTimer::singleShot(900, qApp, [] { QApplication::closeAllWindows(); QCoreApplication::quit(); });
		});
	});
	dlg->show();
}

} // namespace updates
