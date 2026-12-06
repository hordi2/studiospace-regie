#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QVector>
#include <functional>

// Annuler / rétablir (Ctrl+Z, Ctrl+Maj+Z) for the changes made in the régie:
// shots removed, renamed or re-framed, habillage graphics added, edited or
// removed. Live actions (cut, on air, recording) are not undone: they have
// already gone out.
class UndoStack : public QObject {
	Q_OBJECT
public:
	using Fn = std::function<void()>;
	explicit UndoStack(QObject *parent = nullptr) : QObject(parent) {}

	// `key`: successive changes with the same key within 2 s merge into one
	// step (a slider being dragged, a name being typed).
	void push(const QString &label, Fn undo, Fn redo, const QString &key = {});
	bool canUndo() const { return !m_done.isEmpty(); }
	bool canRedo() const { return !m_undone.isEmpty(); }
	QString undoLabel() const { return canUndo() ? m_done.last().label : QString(); }
	QString redoLabel() const { return canRedo() ? m_undone.last().label : QString(); }
	void undo();
	void redo();
	// True while a step is being undone or redone: changes made then are not
	// recorded again.
	bool replaying() const { return m_replaying; }

signals:
	void changed();

private:
	struct Step {
		QString label, key;
		Fn undo, redo;
		qint64 at = 0;
	};
	QVector<Step> m_done, m_undone;
	bool m_replaying = false;
	QElapsedTimer m_clock;
};
