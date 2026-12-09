#pragma once
#include <QStringList>

namespace edit {
// Builds a demo edit from media files (intro, clips with looks and
// transitions, a slow motion, a title, a photo overlay, a window), writes
// still frames of the key moments, the project file, and exports it.
// --montage-demo dir --fond a.mp4,b.mp4,photo.jpg [--montage-taille 2160] [--montage-format 9:16]
int runBridgeTest(const QString &dir, const QStringList &files);
// Chroma key + stabilisation check (files: shaky video, green-screen video, background photo).
int runKeyStabTest(const QString &dir, const QStringList &files);
// Sound check: voice + music files → ducking, noise reduction, -14 LUFS export.
int runSoundTest(const QString &dir, const QStringList &files);
// Export check: H.264, H.265 and ProRes of a short film with chapters.
int runExportTest(const QString &dir, const QStringList &files);
// Lot 3 check: silences, text editing, animated subtitles, search, angles, 9:16 (files: wide.jpg, person1.jpg, person2.jpg).
int runAiTest(const QString &dir, const QStringList &files);
int runDemo(const QString &dir, const QStringList &media, int shortSide, const QString &format);
}
