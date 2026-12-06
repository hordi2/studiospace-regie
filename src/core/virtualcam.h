#pragma once
#include <obs.h>
#include <QString>

// The programme as a webcam other apps can pick (Zoom, Teams, Meet, WhatsApp
// Desktop). libobs' "virtualcam_output": a DirectShow camera on Windows,
// v4l2loopback on Linux. On macOS the camera is a system extension that only
// an app signed by an Apple developer account can install.
namespace virtualcam {
bool available(QString *why = nullptr);
// Windows: the camera has to be registered once (administrator prompt).
bool ensureInstalled(QString *why = nullptr);
bool start(QString *why = nullptr);
void stop();
bool active();
}
