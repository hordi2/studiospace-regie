#pragma once
#include <QColor>
#include <QString>

// StudioSpace charter: flat colours, Sora for titles, DM Sans for text.
// The only gradient in the app is inside the audio meters (green → yellow).
namespace theme {
inline const QColor Blue("#1A5BFF");     // action, selection, top bar
inline const QColor Night("#070B24");    // app background
inline const QColor NightLight("#0D1846"); // panels
inline const QColor Sky("#7EA6FF");      // automatic, information
inline const QColor Red("#FF3D57");      // live, program
inline const QColor Green("#22C55E");    // preview, ready
inline const QColor Yellow("#FFD60A");   // top of the audio meters
inline const QColor Muted("#8A95C9");    // secondary text

void loadFonts();
QString styleSheet();
}
