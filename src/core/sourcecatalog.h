#pragma once
#include <obs.h>
#include <QString>
#include <QStringList>
#include <QVector>

// What the "Ajouter une source" screen can offer, mapped to libobs input
// types per operating system.
struct SourceCategory {
	enum Kind { Devices, File, Network, Guest, Link, Unavailable };
	QString key;         // "camera", "ndi", "phone", "guest", "media", "screen"
	QString label;       // "Caméra par câble"
	QString description; // one line under the label
	Kind kind = Devices;
	QString sourceId;    // libobs input id available on this machine ("" = none)
	QString deviceKey;   // settings key holding the device choice
	QString missing;     // why it is unavailable, shown to the user
};

struct SourceDevice {
	QString name; // shown to the user
	QString value; // stored in the settings (string)
};

namespace catalog {
QVector<SourceCategory> categories();
// Microphones and line inputs (sound cards, USB mics, consoles).
SourceCategory micCategory();
// What the computer itself plays (videos, music, a call): desktop audio capture.
SourceCategory computerSoundCategory();
obs_data_t *computerSoundSettings(const SourceCategory &c);
// One application's sound only (Mac 13+, Windows 10 2004+). Devices = the applications.
SourceCategory appSoundCategory();
// Devices the input type reports right now (cameras, NDI senders, screens).
QVector<SourceDevice> devices(const SourceCategory &c);
// Settings for a new input of this category using the chosen device / file / port.
obs_data_t *settingsFor(const SourceCategory &c, const QString &value);
// Address phones and encoders push to for the "phone" category.
QString phoneUrl(int port);
// Same machine address, any scheme ("rtmp" for the "software" category).
QString localUrl(const QString &scheme, int port, const QString &path = {});
// Images of a folder, sorted by name (photo slideshows, exported presentations).
QStringList imagesIn(const QString &folder);
}
