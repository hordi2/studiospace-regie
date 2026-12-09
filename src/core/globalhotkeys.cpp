#include "globalhotkeys.h"
#include <QCoreApplication>
#include <QGuiApplication>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <Carbon/Carbon.h>
#else
#include <QtGui/qguiapplication_platform.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <xcb/xcb.h>
#endif

GlobalHotkeys *GlobalHotkeys::instance()
{
	static GlobalHotkeys *g = new GlobalHotkeys;
	return g;
}

GlobalHotkeys::GlobalHotkeys() : QObject(qApp)
{
	qApp->installNativeEventFilter(this);
}

GlobalHotkeys::~GlobalHotkeys()
{
	clearAll();
}

bool GlobalHotkeys::set(int id, const QKeySequence &seq)
{
	clear(id);
	if (seq.isEmpty())
		return true;
	const QKeyCombination c = seq[0];
	if (!registerKey(id, int(c.key()), c.keyboardModifiers()))
		return false;
	m_seq[id] = seq;
	return true;
}

void GlobalHotkeys::clear(int id)
{
	if (m_native.contains(id))
		unregisterKey(id);
	m_native.remove(id);
	m_seq.remove(id);
}

void GlobalHotkeys::clearAll()
{
	for (int id : m_seq.keys())
		clear(id);
}

// ---------------------------------------------------------------------------
#if defined(Q_OS_WIN)

static UINT winKey(int key)
{
	if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
		return UINT(key); // same codes as ASCII
	if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
		return VK_F1 + UINT(key - Qt::Key_F1);
	switch (key) {
	case Qt::Key_Space: return VK_SPACE;
	case Qt::Key_Return:
	case Qt::Key_Enter: return VK_RETURN;
	case Qt::Key_Left: return VK_LEFT;
	case Qt::Key_Right: return VK_RIGHT;
	case Qt::Key_Up: return VK_UP;
	case Qt::Key_Down: return VK_DOWN;
	default: return 0;
	}
}

bool GlobalHotkeys::registerKey(int id, int key, Qt::KeyboardModifiers mods)
{
	const UINT vk = winKey(key);
	if (!vk)
		return false;
	UINT m = MOD_NOREPEAT;
	if (mods & Qt::ControlModifier) m |= MOD_CONTROL;
	if (mods & Qt::AltModifier) m |= MOD_ALT;
	if (mods & Qt::ShiftModifier) m |= MOD_SHIFT;
	if (mods & Qt::MetaModifier) m |= MOD_WIN;
	if (!RegisterHotKey(nullptr, id, m, vk))
		return false;
	m_native[id] = {vk, m, nullptr};
	return true;
}

void GlobalHotkeys::unregisterKey(int id)
{
	UnregisterHotKey(nullptr, id);
}

bool GlobalHotkeys::nativeEventFilter(const QByteArray &type, void *message, qintptr *)
{
	if (type != "windows_generic_MSG")
		return false;
	const MSG *msg = static_cast<const MSG *>(message);
	if (msg->message == WM_HOTKEY && m_native.contains(int(msg->wParam))) {
		emit activated(int(msg->wParam));
		return true;
	}
	return false;
}

// ---------------------------------------------------------------------------
#elif defined(Q_OS_MACOS)

static OSStatus onMacHotKey(EventHandlerCallRef, EventRef event, void *self)
{
	EventHotKeyID hk;
	if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof(hk), nullptr, &hk) == noErr)
		QMetaObject::invokeMethod(static_cast<GlobalHotkeys *>(self), "activated", Qt::QueuedConnection,
					  Q_ARG(int, int(hk.id)));
	return noErr;
}

static UInt32 macKey(int key)
{
	static const UInt32 letters[26] = {kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G,
					   kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N,
					   kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U,
					   kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z};
	static const UInt32 digits[10] = {kVK_ANSI_0, kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4,
					  kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9};
	static const UInt32 fkeys[12] = {kVK_F1, kVK_F2, kVK_F3, kVK_F4, kVK_F5, kVK_F6,
					 kVK_F7, kVK_F8, kVK_F9, kVK_F10, kVK_F11, kVK_F12};
	if (key >= Qt::Key_A && key <= Qt::Key_Z)
		return letters[key - Qt::Key_A];
	if (key >= Qt::Key_0 && key <= Qt::Key_9)
		return digits[key - Qt::Key_0];
	if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
		return fkeys[key - Qt::Key_F1];
	switch (key) {
	case Qt::Key_Space: return kVK_Space;
	case Qt::Key_Return:
	case Qt::Key_Enter: return kVK_Return;
	case Qt::Key_Left: return kVK_LeftArrow;
	case Qt::Key_Right: return kVK_RightArrow;
	case Qt::Key_Up: return kVK_UpArrow;
	case Qt::Key_Down: return kVK_DownArrow;
	default: return 0xFFFF;
	}
}

bool GlobalHotkeys::registerKey(int id, int key, Qt::KeyboardModifiers mods)
{
	const UInt32 code = macKey(key);
	if (code == 0xFFFF)
		return false;
	if (!m_handler) {
		EventTypeSpec spec = {kEventClassKeyboard, kEventHotKeyPressed};
		EventHandlerRef h = nullptr;
		InstallApplicationEventHandler(&onMacHotKey, 1, &spec, this, &h);
		m_handler = h;
	}
	// On the Mac, Qt calls Cmd "Control" and Control "Meta".
	UInt32 m = 0;
	if (mods & Qt::ControlModifier) m |= cmdKey;
	if (mods & Qt::AltModifier) m |= optionKey;
	if (mods & Qt::ShiftModifier) m |= shiftKey;
	if (mods & Qt::MetaModifier) m |= controlKey;
	EventHotKeyID hk;
	hk.signature = 'SSPC';
	hk.id = UInt32(id);
	EventHotKeyRef ref = nullptr;
	if (RegisterEventHotKey(code, m, hk, GetApplicationEventTarget(), 0, &ref) != noErr || !ref)
		return false;
	m_native[id] = {code, m, ref};
	return true;
}

void GlobalHotkeys::unregisterKey(int id)
{
	if (void *ref = m_native.value(id).ref)
		UnregisterEventHotKey(static_cast<EventHotKeyRef>(ref));
}

bool GlobalHotkeys::nativeEventFilter(const QByteArray &, void *, qintptr *)
{
	return false; // Carbon calls onMacHotKey
}

// ---------------------------------------------------------------------------
#else

static Display *x11()
{
	auto *x = qApp ? qApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
	return x ? x->display() : nullptr;
}

static KeySym x11Key(int key)
{
	if (key >= Qt::Key_A && key <= Qt::Key_Z)
		return XK_a + (key - Qt::Key_A);
	if (key >= Qt::Key_0 && key <= Qt::Key_9)
		return XK_0 + (key - Qt::Key_0);
	if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
		return XK_F1 + (key - Qt::Key_F1);
	switch (key) {
	case Qt::Key_Space: return XK_space;
	case Qt::Key_Return:
	case Qt::Key_Enter: return XK_Return;
	case Qt::Key_Left: return XK_Left;
	case Qt::Key_Right: return XK_Right;
	case Qt::Key_Up: return XK_Up;
	case Qt::Key_Down: return XK_Down;
	default: return NoSymbol;
	}
}

namespace {
bool g_grabFailed = false;
int onGrabError(Display *, XErrorEvent *e)
{
	if (e->error_code == BadAccess)
		g_grabFailed = true;
	return 0;
}
// NumLock and CapsLock must not stop the combination.
const unsigned kLocks[] = {0, Mod2Mask, LockMask, Mod2Mask | LockMask};
} // namespace

bool GlobalHotkeys::registerKey(int id, int key, Qt::KeyboardModifiers mods)
{
	Display *d = x11();
	const KeySym sym = x11Key(key);
	if (!d || sym == NoSymbol)
		return false;
	const KeyCode code = XKeysymToKeycode(d, sym);
	if (!code)
		return false;
	unsigned m = 0;
	if (mods & Qt::ControlModifier) m |= ControlMask;
	if (mods & Qt::AltModifier) m |= Mod1Mask;
	if (mods & Qt::ShiftModifier) m |= ShiftMask;
	if (mods & Qt::MetaModifier) m |= Mod4Mask;
	XSync(d, False);
	g_grabFailed = false;
	auto old = XSetErrorHandler(onGrabError);
	for (unsigned l : kLocks)
		XGrabKey(d, code, m | l, DefaultRootWindow(d), True, GrabModeAsync, GrabModeAsync);
	XSync(d, False);
	XSetErrorHandler(old);
	if (g_grabFailed) {
		for (unsigned l : kLocks)
			XUngrabKey(d, code, m | l, DefaultRootWindow(d));
		XSync(d, False);
		return false;
	}
	m_native[id] = {code, m, nullptr};
	return true;
}

void GlobalHotkeys::unregisterKey(int id)
{
	Display *d = x11();
	if (!d)
		return;
	const Native n = m_native.value(id);
	for (unsigned l : kLocks)
		XUngrabKey(d, n.code, n.mods | l, DefaultRootWindow(d));
	XSync(d, False);
}

bool GlobalHotkeys::nativeEventFilter(const QByteArray &type, void *message, qintptr *)
{
	if (type != "xcb_generic_event_t")
		return false;
	auto *ev = static_cast<xcb_generic_event_t *>(message);
	if ((ev->response_type & ~0x80) != XCB_KEY_PRESS)
		return false;
	auto *kp = reinterpret_cast<xcb_key_press_event_t *>(ev);
	const unsigned state = kp->state & (ControlMask | Mod1Mask | ShiftMask | Mod4Mask);
	for (auto it = m_native.cbegin(); it != m_native.cend(); ++it)
		if (it->code == kp->detail && it->mods == state) {
			emit activated(it.key());
			return true;
		}
	return false;
}

#endif
