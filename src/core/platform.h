#pragma once
#include <graphics/graphics.h>
#include <QString>
#include <QVector>
#include <QWidget>
#include <functional>

// Small per-OS layer: everything that differs between macOS, Windows and Linux.
namespace platform {
// Called before QApplication exists (macOS: the web page engine, CEF, needs an
// NSApplication that tells it when an event is being handled).
void beforeApp();
// Called before obs_startup (Linux needs the X11/Wayland display).
void prepareObs();
// Fills the native window handle libobs draws the preview into.
void fillWindow(gs_window &out, QWidget *w);
// Keeps a window of the régie out of screen captures (a screen source showing
// the screen where the régie or the multiview is would film itself without
// end). Windows 10 2004+: WDA_EXCLUDEFROMCAPTURE. macOS: done by the capture
// source itself ("hide_obs"). Linux: nothing.
void excludeFromCapture(QWidget *window);
// Graphics backend libobs loads: Metal/OpenGL on macOS, Direct3D 11 on Windows.
const char *graphicsModule();

// Cameras plugged by cable ("Caméra par câble").
// macOS: lets iPhones and iPads plugged by cable (and AirPlay screens) appear
// as cameras: their screen becomes a source. Called once at start, because the
// devices show up a few seconds after it.
void allowPhoneScreens();
enum class CameraAccess { Granted, Denied, NotAsked };
// Whether the system lets this app film (macOS privacy; Windows and Linux: Granted).
CameraAccess cameraAccess();
// Asks the system once (macOS shows its dialog); done(granted) on the main thread.
void requestCameraAccess(std::function<void(bool)> done);
// Opens the system page where the camera is allowed for StudioSpace.
void openCameraSettings();
// macOS: forgets the camera answer given to StudioSpace (tccutil reset), so
// the system asks again. Needed after an update: the app is not signed by an
// Apple developer account, each version has a new signature, and macOS can
// keep refusing the new one silently (or show it ticked while refusing it).
void resetCameraAccess();
// Everything the system sees, for the "Diagnostic caméras" window: permission,
// every capture device of every type, every USB device (vendor:product).
QString cameraReport();
// Everything plugged by USB right now (hubs left out), to explain a device that
// is plugged but sends no picture (camera not in webcam mode, phone…).
struct UsbDevice {
	quint16 vendor = 0;
	QString product;
};
QVector<UsbDevice> usbDevices();
// macOS 14 and later: cameras the camera module of libobs does not look for
// (an iPhone as Continuity Camera, once the app opts in to that type, and
// the newer "External" type). name + unique id, the value of "device".
struct CameraDevice {
	QString name, id;
};
QVector<CameraDevice> extraCameras();
// Whether the camera with this unique id (value of "device") is there right
// now (an iPhone in Continuity Camera leaves when it goes out of range).
// Only looks: never opens the camera, so it never wakes the phone.
bool cameraPresent(const QString &id);
// Whether it is an iPhone or an iPad (Continuity Camera, or by cable).
bool isPhoneCamera(const QString &id);
// Same for a microphone (Core Audio UID, value of "device_id"): the iPhone's
// microphone, in Continuity, wakes the phone too.
bool micPresent(const QString &uid);
bool isPhoneMic(const QString &uid);
}
