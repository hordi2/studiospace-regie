#include "platform.h"
#import <AppKit/AppKit.h>

namespace platform {
void prepareObs() {}
void fillWindow(gs_window &out, QWidget *w)
{
	out.view = (__bridge NSView *)(void *)w->winId();
}
// OpenGL is libobs' stable path on macOS today; the Metal renderer is tested in P1.
const char *graphicsModule()
{
	const char *env = getenv("STUDIOSPACE_GRAPHICS");
	return env && *env ? env : "libobs-opengl";
}
}
