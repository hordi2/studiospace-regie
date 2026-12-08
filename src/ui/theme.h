#pragma once
#include <QColor>
#include <QString>

// StudioSpace charter: flat colours, Sora for titles, DM Sans for text.
// The only gradient in the app is inside the audio meters (green → yellow).
//
// Two looks, same shapes: "noir" (black dominates, the charter blue and red
// stay on actions and on-air marks) and "bleu" (night blue). Floating
// capsules with a thin light outline, a thin rail on the left.
namespace theme {
inline const QColor Blue("#1A5BFF");   // action, selection
inline const QColor Sky("#7EA6FF");    // automatic, information
inline const QColor Red("#FF3D57");    // live, program
inline const QColor Green("#22C55E");  // preview, ready
inline const QColor Yellow("#FFD60A"); // top of the audio meters
// Set by setVariant():
inline QColor Night("#000000");      // app background
inline QColor NightLight("#0E0E11"); // panels
inline QColor Muted("#8E8E98");      // secondary text
inline QColor Track(255, 255, 255, 34); // empty meter track

void loadFonts();
// "noir" (default) or "bleu"; kept in the settings.
QString variant();
void setVariant(const QString &name);
QString styleSheet();
}
