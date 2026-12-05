#pragma once
#include <QImage>
#include <QString>

// QR code of a link, white modules on transparent, for the dark theme
// (phones read inverted codes) — or dark on white when `onWhite` is set.
QImage qrImage(const QString &text, int pixels, bool onWhite = true);
