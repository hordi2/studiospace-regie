#pragma once
#include <QString>
#include <QStringList>

// "Caméra par câble": devices plugged by USB (USB-C included) that send no
// picture yet. Each line names the device and says what to switch on it, so a
// camera or a phone that is plugged is never silently missing from the list.
namespace usbhints {
struct Hint {
	QString device; // "Sony ILCE-7M4", "iPhone"
	QString advice; // what to do, one or two sentences
};
// cameraNames: the cameras already offered, a device seen there gets no hint.
QVector<Hint> forPlugged(const QStringList &cameraNames);
// What to check when no camera at all shows (permission, cable, adapter).
QString whenNothing();
}
