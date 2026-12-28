#include "platform.h"
#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#include <string>

// CEF (web page sources) asks the application whether it is inside sendEvent.
@protocol CrAppProtocol
- (BOOL)isHandlingSendEvent;
@end

@interface SSApplication : NSApplication <CrAppProtocol>
@property (nonatomic, getter=isHandlingSendEvent) BOOL handlingSendEvent;
@end

@implementation SSApplication
- (void)sendEvent:(NSEvent *)event
{
	_handlingSendEvent = YES;
	[super sendEvent:event];
	_handlingSendEvent = NO;
}
@end

namespace platform {
void beforeApp()
{
	[[NSThread new] start]; // makes Cocoa multithreaded before CEF starts
	[SSApplication sharedApplication];
}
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
QVector<QPair<QString, QString>> continuityCameras()
{
	QVector<QPair<QString, QString>> out;
	if (@available(macOS 14, *)) {
		AVCaptureDeviceDiscoverySession *s = [AVCaptureDeviceDiscoverySession
			discoverySessionWithDeviceTypes:@[AVCaptureDeviceTypeContinuityCamera]
					      mediaType:AVMediaTypeVideo
					       position:AVCaptureDevicePositionUnspecified];
		for (AVCaptureDevice *d in s.devices)
			out.append({QString::fromNSString(d.localizedName), QString::fromNSString(d.uniqueID)});
	}
	return out;
}
}
