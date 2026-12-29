#pragma once
#include <QString>
#include <QUrl>
#include <functional>

class QObject;
class QWidget;

// « Nouvelle version » : when the computer is online, the app asks
// studiospace-telechargements which build is published. If it is another
// build, the régie shows it and installs it itself: download, check,
// unpack, close, replace, reopen. Settings and projects live in the user's
// data folder, so they stay as they are.
namespace updates {

struct Release {
	QString build;   // short git commit of the published build
	QString date;    // YYYY-MM-DD
	QString notes;   // what is new (optional)
	QUrl zip;        // the archive for this computer (Mac or Windows)
	QString sha256;  // its checksum (optional, checked when given)
	qint64 size = 0; // its size in bytes (optional, checked when given)
};

// The build of this copy ("dev" for a local build).
QString build();
// Where to download the new version by hand.
QString downloadPage();
// Asks for the published build; calls back when it is not this one (never
// for "dev", unless STUDIOSPACE_VERSION_URL is set to test).
void check(QObject *context, std::function<void(const Release &)> newer);
// Can this copy replace itself? false on Linux, for a local build, when the
// app runs from a read-only place (Mac: not yet moved to Applications) or
// from a folder the user cannot write to. *why says what to do instead.
bool canInstall(QString *why = nullptr);
// The « Nouvelle version » window: what is new, then download and install.
// busy() is asked before closing the app: true while live or recording.
void showDialog(QWidget *parent, const Release &release, std::function<bool()> busy);

} // namespace updates
