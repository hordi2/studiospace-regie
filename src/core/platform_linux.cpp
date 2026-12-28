#include "platform.h"
#include <obs-nix-platform.h>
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
void fillWindow(gs_window &out, QWidget *w)
{
	out.id = (uint32_t)w->winId();
	out.display = x11Display();
}
const char *graphicsModule() { return "libobs-opengl"; }
QVector<QPair<QString, QString>> continuityCameras()
{
	return {};
}
}
