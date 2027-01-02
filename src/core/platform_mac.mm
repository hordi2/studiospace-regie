#include "platform.h"
#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#include <CoreMediaIO/CMIOHardware.h>
#include <CoreAudio/CoreAudio.h>
#include <IOKit/IOKitLib.h>
#include <QProcess>
#include <string>
#include <vector>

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
void excludeFromCapture(QWidget *) {}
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

void allowPhoneScreens()
{
	// Same switch as QuickTime's "Nouvel enregistrement vidéo › iPhone": without
	// it, an iPhone or iPad plugged by cable is never offered as a camera.
	UInt32 allow = 1;
	CMIOObjectPropertyAddress a = {kCMIOHardwarePropertyAllowScreenCaptureDevices, kCMIOObjectPropertyScopeGlobal,
				       kCMIOObjectPropertyElementMain};
	CMIOObjectSetPropertyData(kCMIOObjectSystemObject, &a, 0, NULL, sizeof(allow), &allow);
	a.mSelector = kCMIOHardwarePropertyAllowWirelessScreenCaptureDevices;
	CMIOObjectSetPropertyData(kCMIOObjectSystemObject, &a, 0, NULL, sizeof(allow), &allow);
}

CameraAccess cameraAccess()
{
	switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]) {
	case AVAuthorizationStatusAuthorized:
		return CameraAccess::Granted;
	case AVAuthorizationStatusNotDetermined:
		return CameraAccess::NotAsked;
	default: // denied, or restricted by the Mac's administrator
		return CameraAccess::Denied;
	}
}

void requestCameraAccess(std::function<void(bool)> done)
{
	auto *cb = new std::function<void(bool)>(std::move(done));
	[AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo
				 completionHandler:^(BOOL granted) {
				   dispatch_async(dispatch_get_main_queue(), ^{
				     (*cb)(granted);
				     delete cb;
				   });
				 }];
}

void openCameraSettings()
{
	NSURL *url = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Camera"];
	[[NSWorkspace sharedWorkspace] openURL:url];
}

static QString registryString(io_object_t o, CFStringRef key)
{
	CFTypeRef v = IORegistryEntryCreateCFProperty(o, key, kCFAllocatorDefault, 0);
	QString out;
	if (v && CFGetTypeID(v) == CFStringGetTypeID())
		out = QString::fromNSString((__bridge NSString *)v);
	if (v)
		CFRelease(v);
	return out;
}

static int registryInt(io_object_t o, CFStringRef key)
{
	CFTypeRef v = IORegistryEntryCreateCFProperty(o, key, kCFAllocatorDefault, 0);
	int out = -1;
	if (v && CFGetTypeID(v) == CFNumberGetTypeID())
		CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &out);
	if (v)
		CFRelease(v);
	return out;
}

QVector<UsbDevice> usbDevices()
{
	QVector<UsbDevice> out;
	io_iterator_t it = 0;
	if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it) != KERN_SUCCESS)
		return out;
	while (io_object_t dev = IOIteratorNext(it)) {
		if (registryInt(dev, CFSTR("bDeviceClass")) != 9) { // 9 = hub
			UsbDevice d;
			d.vendor = quint16(registryInt(dev, CFSTR("idVendor")));
			d.product = registryString(dev, CFSTR("USB Product Name"));
			if (d.product.isEmpty())
				d.product = registryString(dev, CFSTR("kUSBProductString"));
			out << d;
		}
		IOObjectRelease(dev);
	}
	IOObjectRelease(it);
	return out;
}

// Every capture device macOS sees, whatever its type: the régie adds the ones
// the camera module left out (duplicates are dropped by the caller).
static NSArray *allCaptureTypes()
{
	NSMutableArray *types = [NSMutableArray arrayWithArray:@[AVCaptureDeviceTypeBuiltInWideAngleCamera]];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	[types addObject:AVCaptureDeviceTypeExternalUnknown];
#pragma clang diagnostic pop
	if (@available(macOS 13, *))
		[types addObject:AVCaptureDeviceTypeDeskViewCamera];
	if (@available(macOS 14, *)) {
		// This type only for apps that opt in (Info.plist); otherwise an iPhone
		// shows as "External", and asking for it is not worth the risk.
		if ([[[NSBundle mainBundle] objectForInfoDictionaryKey:@"NSCameraUseContinuityCameraDeviceType"] boolValue])
			[types addObject:AVCaptureDeviceTypeContinuityCamera];
		[types addObject:AVCaptureDeviceTypeExternal];
	}
	return types;
}

QVector<CameraDevice> extraCameras()
{
	QVector<CameraDevice> out;
	for (AVMediaType media in @[AVMediaTypeVideo, AVMediaTypeMuxed]) {
		AVCaptureDeviceDiscoverySession *s =
			[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:allCaptureTypes()
									       mediaType:media
										position:AVCaptureDevicePositionUnspecified];
		for (AVCaptureDevice *d in s.devices)
			out << CameraDevice{QString::fromNSString(d.localizedName), QString::fromNSString(d.uniqueID)};
	}
	return out;
}

bool cameraPresent(const QString &id)
{
	if (id.isEmpty())
		return false;
	@autoreleasepool {
		AVCaptureDevice *d = [AVCaptureDevice deviceWithUniqueID:id.toNSString()];
		return d && d.connected;
	}
}

bool isPhoneCamera(const QString &id)
{
	if (id.isEmpty())
		return false;
	@autoreleasepool {
		AVCaptureDevice *d = [AVCaptureDevice deviceWithUniqueID:id.toNSString()];
		if (!d)
			return false;
		if (@available(macOS 13.0, *)) {
			if (d.continuityCamera)
				return true;
		}
		NSString *model = d.modelID ?: @"";
		NSString *name = d.localizedName ?: @"";
		return [model hasPrefix:@"iPhone"] || [model hasPrefix:@"iPad"] ||
		       [name rangeOfString:@"iPhone" options:NSCaseInsensitiveSearch].location != NSNotFound ||
		       [name rangeOfString:@"iPad" options:NSCaseInsensitiveSearch].location != NSNotFound;
	}
}

namespace {
// Name of the Core Audio input whose UID is uid, or "" when it is not there.
QString micName(const QString &uid, bool *found)
{
	*found = false;
	AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
					kAudioObjectPropertyElementMain};
	UInt32 size = 0;
	if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr || !size)
		return {};
	std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
	if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, ids.data()) != noErr)
		return {};
	for (AudioObjectID dev : ids) {
		CFStringRef ref = nullptr;
		UInt32 sz = sizeof(ref);
		AudioObjectPropertyAddress u = {kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal,
						kAudioObjectPropertyElementMain};
		if (AudioObjectGetPropertyData(dev, &u, 0, nullptr, &sz, &ref) != noErr || !ref)
			continue;
		const QString devUid = QString::fromCFString(ref);
		CFRelease(ref);
		if (devUid != uid)
			continue;
		*found = true;
		CFStringRef name = nullptr;
		sz = sizeof(name);
		AudioObjectPropertyAddress n = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
						kAudioObjectPropertyElementMain};
		QString out;
		if (AudioObjectGetPropertyData(dev, &n, 0, nullptr, &sz, &name) == noErr && name) {
			out = QString::fromCFString(name);
			CFRelease(name);
		}
		return out;
	}
	return {};
}
} // namespace

bool micPresent(const QString &uid)
{
	bool found = false;
	micName(uid, &found);
	return found;
}

bool isPhoneMic(const QString &uid)
{
	bool found = false;
	const QString name = micName(uid, &found);
	return name.contains("iPhone", Qt::CaseInsensitive) || name.contains("iPad", Qt::CaseInsensitive);
}

void resetCameraAccess()
{
	NSString *bid = [[NSBundle mainBundle] bundleIdentifier];
	QProcess::execute("/usr/bin/tccutil", {"reset", "Camera", bid ? QString::fromNSString(bid) : QString("com.studiospace.regie")});
}

QString cameraReport()
{
	QString r;
	switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]) {
	case AVAuthorizationStatusAuthorized: r += "Autorisation caméra : accordée\n"; break;
	case AVAuthorizationStatusNotDetermined: r += "Autorisation caméra : pas encore demandée\n"; break;
	case AVAuthorizationStatusDenied: r += "Autorisation caméra : REFUSÉE\n"; break;
	default: r += "Autorisation caméra : bloquée par l'administrateur\n"; break;
	}
	r += QString("macOS %1\n").arg(QString::fromNSString([[NSProcessInfo processInfo] operatingSystemVersionString]));
	NSArray *types = allCaptureTypes();
	NSMutableSet *seen = [NSMutableSet set];
	r += "\nCaméras vues par macOS :\n";
	for (AVMediaType media in @[AVMediaTypeVideo, AVMediaTypeMuxed]) {
		AVCaptureDeviceDiscoverySession *ds =
			[AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
									       mediaType:media
										position:AVCaptureDevicePositionUnspecified];
		for (AVCaptureDevice *d in ds.devices) {
			if ([seen containsObject:d.uniqueID])
				continue;
			[seen addObject:d.uniqueID];
			r += QString("  • %1 · %2 · %3 · %4\n")
				     .arg(QString::fromNSString(d.localizedName), QString::fromNSString(d.deviceType),
					  QString::fromNSString(d.modelID), d.connected ? "branchée" : "débranchée");
		}
	}
	if (seen.count == 0)
		r += "  (aucune)\n";
	r += "\nAppareils USB :\n";
	for (const UsbDevice &u : usbDevices())
		r += QString("  • %1 (%2)\n").arg(u.product.isEmpty() ? QString("sans nom") : u.product)
			     .arg(u.vendor, 4, 16, QChar('0'));
	return r;
}
}
