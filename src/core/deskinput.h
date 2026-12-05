#pragma once
#include <obs.h>
#include <QString>
#include <QVector>

// A digital mixing desk (or any multi-input sound card) on one USB cable:
// each of its inputs becomes a separate strip of the console. libobs sound
// sources only take the first two channels of a device, so the device is
// opened here, once, and every input is handed to its own source.
namespace desk {

struct Device {
	QString name;
	int channels = 0; // inputs the device offers
};

QVector<Device> devices();
// Adds "Console de test (8 entrées)", which plays a different note on each
// input, to the list (demo and tests).
void setTestDevice(bool on);
QString testDeviceName();

void registerSource(); // "studiospace_desk_input"

// One input (or a stereo pair starting at channel) of the device.
obs_source_t *createInput(const QString &name, const QString &device, int channel, bool stereo);

// Closes every device (at exit).
void shutdown();

} // namespace desk
