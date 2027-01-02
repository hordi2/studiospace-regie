#include "platform.h"
#include <obs-nix-platform.h>
#include <QDir>
#include <QFile>
#include <QGuiApplication>

namespace platform {
void beforeApp() {}
static void *x11Display()
{
	auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
	return x11 ? x11->display() : nullptr;
}
void prepareObs()
{
	obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
	obs_set_nix_platform_display(x11Display());
}
void excludeFromCapture(QWidget *) {}
void fillWindow(gs_window &out, QWidget *w)
{
	out.id = (uint32_t)w->winId();
	out.display = x11Display();
}
const char *graphicsModule() { return "libobs-opengl"; }

void allowPhoneScreens() {}
CameraAccess cameraAccess() { return CameraAccess::Granted; }
void requestCameraAccess(std::function<void(bool)> done) { done(true); }
void openCameraSettings() {}

static QString readLine(const QString &path)
{
	QFile f(path);
	return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readLine()).trimmed() : QString();
}

QVector<UsbDevice> usbDevices()
{
	QVector<UsbDevice> out;
	const QDir dir("/sys/bus/usb/devices");
	for (const QString &e : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		const QString base = dir.filePath(e) + "/";
		if (e.contains(':') || !QFile::exists(base + "idVendor") || readLine(base + "bDeviceClass") == "09")
			continue;
		UsbDevice d;
		d.vendor = quint16(readLine(base + "idVendor").toUInt(nullptr, 16));
		d.product = readLine(base + "product");
		out << d;
	}
	// Test: STUDIOSPACE_USB_TEST="054c:ILCE-7M4,05ac:iPhone" pretends these are plugged.
	for (const QString &spec : qEnvironmentVariable("STUDIOSPACE_USB_TEST").split(',', Qt::SkipEmptyParts)) {
		UsbDevice d;
		d.vendor = quint16(spec.section(':', 0, 0).toUInt(nullptr, 16));
		d.product = spec.section(':', 1);
		out << d;
	}
	return out;
}
QVector<CameraDevice> extraCameras() { return {}; }
// Test: STUDIOSPACE_PHONE_ABSENT=<device id> acts as a phone gone out of range.
bool cameraPresent(const QString &id)
{
	return !id.isEmpty() && qEnvironmentVariable("STUDIOSPACE_PHONE_ABSENT") != id;
}
bool isPhoneCamera(const QString &id) { return id.contains("iPhone", Qt::CaseInsensitive); }
bool micPresent(const QString &uid) { return cameraPresent(uid); }
bool isPhoneMic(const QString &uid) { return isPhoneCamera(uid); }
void resetCameraAccess() {}
QString cameraReport()
{
	QString r = "Linux\n\nAppareils USB :\n";
	for (const UsbDevice &u : usbDevices())
		r += QString("  • %1 (%2)\n").arg(u.product).arg(u.vendor, 4, 16, QChar('0'));
	return r;
}
}
