#pragma once
#include <obs.h>
#include <QString>
#include <QStringList>

// NDI cameras on the network (and NDI PTZ control). The NDI runtime is the
// free "NDI Tools" from ndi.video, installed once on the machine; it is loaded
// when the app starts, and NDI stays unavailable without it.
namespace ndi {

bool load();      // finds and loads the runtime; false if not installed
bool available();
QString missingText(); // how to install it, for the user
void registerSource(); // "studiospace_ndi"
QStringList sources(); // NDI sources seen on the network right now
void shutdown();

// PTZ of the NDI camera this source receives (camera name, e.g. "BIRDDOG (CAM)").
bool ptzSupported(const QString &name);
void ptzMove(const QString &name, float pan, float tilt); // speeds -1..1, 0 = stop
void ptzZoom(const QString &name, float speed);           // -1 wide .. 1 tele, 0 = stop
void ptzPreset(const QString &name, int n, bool store);
void ptzAutoFocus(const QString &name);

} // namespace ndi
