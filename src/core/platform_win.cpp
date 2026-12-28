#include "platform.h"

namespace platform {
void beforeApp() {}
void prepareObs() {}
void fillWindow(gs_window &out, QWidget *w) { out.hwnd = (void *)w->winId(); }
const char *graphicsModule() { return "libobs-d3d11"; }
QVector<QPair<QString, QString>> continuityCameras()
{
	return {};
}
}
