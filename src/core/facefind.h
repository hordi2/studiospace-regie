#pragma once
#include <QImage>
#include <QRectF>
#include <QVector>

// Finds the faces in a camera picture, without a neural network: skin-tone
// regions (light and dark skin, YCbCr), shaped like a head, with the dark
// features of a face inside (eyes, brows, mouth, hair) and their horizontal
// lines. Good on a lit podcast or church set; a doubtful mark is easy to remove.
// Returns face boxes in 0..1 picture coordinates, from left to right.
namespace facefind {
QVector<QRectF> faces(const QImage &picture, int maxFaces = 8);
}
