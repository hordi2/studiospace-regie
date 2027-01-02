#pragma once
#include <Qt>

// macOS 27 closes the app (EXC_BREAKPOINT in CGImageCreate, seen in Hordi's
// crash reports 30-31 Dec 2026) when Qt builds a cursor from a picture: Qt's
// own cursor pictures carry a colour profile that macOS 27 refuses. Only the
// shapes that are real macOS cursors (NSCursor) are safe there, so the others
// are swapped for the nearest real one. Other systems keep every shape.
inline Qt::CursorShape safeCursor(Qt::CursorShape s)
{
#ifdef Q_OS_MACOS
	switch (s) {
	case Qt::ArrowCursor:
	case Qt::CrossCursor:
	case Qt::IBeamCursor:
	case Qt::PointingHandCursor:
	case Qt::OpenHandCursor:
	case Qt::ClosedHandCursor:
	case Qt::SizeVerCursor:
	case Qt::SizeHorCursor:
	case Qt::SplitVCursor:
	case Qt::SplitHCursor:
	case Qt::ForbiddenCursor:
	case Qt::DragCopyCursor:
	case Qt::DragLinkCursor:
		return s;
	case Qt::SizeFDiagCursor:
	case Qt::SizeBDiagCursor:
		return Qt::CrossCursor;
	case Qt::SizeAllCursor:
		return Qt::OpenHandCursor;
	case Qt::WhatsThisCursor:
		return Qt::PointingHandCursor;
	default: // Wait, Busy, Blank, UpArrow, Bitmap…: drawn from pictures by Qt
		return Qt::ArrowCursor;
	}
#else
	return s;
#endif
}
