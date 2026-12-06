#include "undo.h"

void UndoStack::push(const QString &label, Fn undo, Fn redo, const QString &key)
{
	if (m_replaying)
		return;
	if (!m_clock.isValid())
		m_clock.start();
	const qint64 now = m_clock.elapsed();
	m_undone.clear();
	if (!key.isEmpty() && !m_done.isEmpty() && m_done.last().key == key && now - m_done.last().at < 2000) {
		m_done.last().redo = std::move(redo); // keeps the first "before"
		m_done.last().at = now;
	} else {
		m_done.push_back({label, key, std::move(undo), std::move(redo), now});
		if (m_done.size() > 100)
			m_done.removeFirst();
	}
	emit changed();
}

void UndoStack::undo()
{
	if (m_done.isEmpty())
		return;
	Step s = m_done.takeLast();
	m_replaying = true;
	s.undo();
	m_replaying = false;
	s.key.clear(); // a redone step never merges
	m_undone.push_back(std::move(s));
	emit changed();
}

void UndoStack::redo()
{
	if (m_undone.isEmpty())
		return;
	Step s = m_undone.takeLast();
	m_replaying = true;
	s.redo();
	m_replaying = false;
	m_done.push_back(std::move(s));
	emit changed();
}
