#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QKeySequence>
#include <QObject>

// "Raccourcis globaux": key combinations that work even when StudioSpace is
// not the window in front (the operator is in the browser, in ProPresenter,
// in a call…). Windows: RegisterHotKey; macOS: Carbon RegisterEventHotKey;
// Linux: XGrabKey on the root window.
//
// Only one key plus modifiers (Ctrl, Alt/Option, Shift, Cmd/Win): letters,
// digits, F1-F12, space, Enter and the arrows. A combination another program
// already holds is refused (set() returns false).
class GlobalHotkeys : public QObject, public QAbstractNativeEventFilter {
	Q_OBJECT
public:
	static GlobalHotkeys *instance();
	~GlobalHotkeys() override;

	bool set(int id, const QKeySequence &seq);
	void clear(int id);
	void clearAll();
	QKeySequence sequence(int id) const { return m_seq.value(id); }

	bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

signals:
	void activated(int id);

private:
	GlobalHotkeys();
	bool registerKey(int id, int key, Qt::KeyboardModifiers mods);
	void unregisterKey(int id);
	QHash<int, QKeySequence> m_seq;
	struct Native {
		quint32 code = 0, mods = 0;
		void *ref = nullptr; // macOS EventHotKeyRef
	};
	QHash<int, Native> m_native;
	void *m_handler = nullptr; // macOS event handler
};
