#include "platform.h"
#import <AppKit/AppKit.h>
#include <string>

namespace platform {
void prepareObs() {}
void fillWindow(gs_window &out, QWidget *w)
{
	out.view = (__bridge NSView *)(void *)w->winId();
}
// OpenGL is libobs' stable path on macOS today; the Metal renderer is tested in P1.
// libobs opens it with dlopen: on macOS it needs the .dylib name, and in the
// packaged app the full path inside Contents/Frameworks.
const char *graphicsModule()
{
	const char *env = getenv("STUDIOSPACE_GRAPHICS");
	const char *name = env && *env ? env : "libobs-opengl";
	static std::string path;
	NSString *file = [NSString stringWithFormat:@"%s.dylib", name];
	NSString *inApp = [[[NSBundle mainBundle] privateFrameworksPath] stringByAppendingPathComponent:file];
	if ([[NSFileManager defaultManager] fileExistsAtPath:inApp])
		path = inApp.fileSystemRepresentation;
	else
		path = file.UTF8String;
	return path.c_str();
}
}
