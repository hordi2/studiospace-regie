#pragma once
#include <graphics/graphics.h>
#include <QPair>
#include <QString>
#include <QVector>
#include <QWidget>

// Small per-OS layer: everything that differs between macOS, Windows and Linux.
namespace platform {
// Called before QApplication exists (macOS: the web page engine, CEF, needs an
// NSApplication that tells it when an event is being handled).
void beforeApp();
// Called before obs_startup (Linux needs the X11/Wayland display).
void prepareObs();
// Fills the native window handle libobs draws the preview into.
void fillWindow(gs_window &out, QWidget *w);
// Graphics backend libobs loads: Metal/OpenGL on macOS, Direct3D 11 on Windows.
const char *graphicsModule();
// macOS: iPhones usable as a camera (Continuity Camera, macOS 14+), as (name, unique id).
// OBS's camera module does not look for them, but opens them by their id. Empty elsewhere.
QVector<QPair<QString, QString>> continuityCameras();
}
