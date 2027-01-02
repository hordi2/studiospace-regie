#include "platform.h"
#include <QDesktopServices>
#include <QRegularExpression>
#include <QUrl>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>

namespace platform {
void beforeApp() {}
void prepareObs() {}
void fillWindow(gs_window &out, QWidget *w) { out.hwnd = (void *)w->winId(); }
void excludeFromCapture(QWidget *window)
{
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
	if (!window)
		return;
	// Older Windows refuses this value: nothing happens there.
	SetWindowDisplayAffinity(HWND(window->winId()), WDA_EXCLUDEFROMCAPTURE);
}
const char *graphicsModule() { return "libobs-d3d11"; }

void allowPhoneScreens() {}
CameraAccess cameraAccess() { return CameraAccess::Granted; }
void requestCameraAccess(std::function<void(bool)> done) { done(true); }
// Windows 10/11 can forbid the camera to desktop apps (Confidentialité › Caméra).
void openCameraSettings() { QDesktopServices::openUrl(QUrl("ms-settings:privacy-webcam")); }

static QString deviceText(HDEVINFO set, SP_DEVINFO_DATA *info, DWORD prop)
{
	wchar_t buf[512] = {};
	DWORD type = 0;
	if (!SetupDiGetDeviceRegistryPropertyW(set, info, prop, &type, (PBYTE)buf, sizeof(buf) - sizeof(wchar_t), nullptr))
		return {};
	return QString::fromWCharArray(buf); // first string of a multi-string
}

QVector<UsbDevice> usbDevices()
{
	QVector<UsbDevice> out;
	HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
	if (set == INVALID_HANDLE_VALUE)
		return out;
	static const QRegularExpression vidRe("VID_([0-9A-Fa-f]{4})");
	SP_DEVINFO_DATA info{};
	info.cbSize = sizeof(info);
	for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
		const QString hw = deviceText(set, &info, SPDRP_HARDWAREID);
		const auto m = vidRe.match(hw);
		// One entry per device, not per interface ("&MI_" = one function of a device).
		if (!m.hasMatch() || hw.contains("&MI_") || hw.contains("ROOT_HUB"))
			continue;
		const QString cls = deviceText(set, &info, SPDRP_CLASS);
		if (cls.compare("USB", Qt::CaseInsensitive) == 0 && deviceText(set, &info, SPDRP_SERVICE).contains("hub", Qt::CaseInsensitive))
			continue;
		UsbDevice d;
		d.vendor = quint16(m.captured(1).toUInt(nullptr, 16));
		d.product = deviceText(set, &info, SPDRP_FRIENDLYNAME);
		if (d.product.isEmpty())
			d.product = deviceText(set, &info, SPDRP_DEVICEDESC);
		out << d;
	}
	SetupDiDestroyDeviceInfoList(set);
	return out;
}
QVector<CameraDevice> extraCameras() { return {}; }
bool cameraPresent(const QString &id) { return !id.isEmpty(); }
bool isPhoneCamera(const QString &) { return false; }
bool micPresent(const QString &uid) { return !uid.isEmpty(); }
bool isPhoneMic(const QString &) { return false; }
void resetCameraAccess() {}
QString cameraReport()
{
	QString r = "Windows : la caméra peut être bloquée dans Paramètres › Confidentialité › Caméra.\n\nAppareils USB :\n";
	for (const UsbDevice &u : usbDevices())
		r += QString("  • %1 (%2)\n").arg(u.product).arg(u.vendor, 4, 16, QChar('0'));
	return r;
}
}
