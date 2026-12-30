#pragma once
#include <obs.h>
#include <QString>
#include <QVector>

// Picture format of one camera: resolution and frames per second, chosen
// among the modes the device itself announces (never a fixed list), so a
// camera that cannot do 4K is never offered 4K.
//
//   Cable / USB-C / iPhone (Continuity Camera) on Mac  -> "macos-avcapture":
//       the formats of AVFoundation ("supported_format" + "frame_rate").
//   Cable / USB-C on Windows                           -> "dshow_input":
//       the capabilities of DirectShow ("resolution" + "frame_interval").
//   Cable on Linux (development)                        -> "v4l2_input".
//   Phone by QR code                                    -> the phone page
//       reports what its camera can do; the régie asks it for a format.
//   NDI, SDI, IP camera, SRT, RTMP                      -> chosen in the camera
//       or the sender; the régie shows what it receives.
namespace camformat {

enum class Kind { None, Cable, Phone, Fixed };

struct Rate {
	double fps = 0;   // 29.97, 30, 60…
	uint32_t num = 0; // fps = num / den
	uint32_t den = 1;
	QString token;    // module value (Mac: format id; Windows: frame interval)
};

struct Mode {
	int width = 0, height = 0;
	QVector<Rate> rates; // highest first
	QString token;       // module value for the resolution (Windows, Linux)
};

struct Choice {
	bool automatic = true;
	int width = 0, height = 0;
	double fps = 0;
};

Kind kindOf(obs_source_t *src);
bool isCamera(obs_source_t *src); // Cable or Phone or Fixed

// Modes announced by the device, biggest first. Empty for Fixed kinds, or a
// Phone that has not connected yet (see phoneDefaults()).
QVector<Mode> modes(obs_source_t *src);
// Phone not connected yet: 720p / 1080p / 4K at 30 or 60, to be checked by the phone.
QVector<Mode> phoneDefaults();
Choice chosen(obs_source_t *src);

// Applies a mode (fps 0 = the highest of that resolution). Returns false when
// the device does not offer it.
bool apply(obs_source_t *src, int width, int height, double fps);
// The régie's choice: 1080p (30 i/s) when the device has it, else its best
// size up to 1080p. Used for every new camera, so none arrives in 640×480.
bool applyBest(obs_source_t *src);
// Cameras saved before this choice existed (left to the device, often in a
// low format): each gets applyBest() once, at start.
void upgradeOldCameras();
// Lets the device choose by itself (what the régie did before).
void applyAutomatic(obs_source_t *src);

// "4K · 3840×2160", "1080p · 1920×1080", "1920×1440 (4:3)".
QString label(int width, int height);
QString fpsLabel(double fps);
// One sentence about this camera: its best mode, and why 4K is missing when
// it is (Continuity Camera, webcam, phone).
QString note(obs_source_t *src, const QVector<Mode> &list);
// Text for an automated test (--format-test): every mode on one line each.
QString describe(const QVector<Mode> &list);

// Pure parsing, used by modes() and by the tests.
// Mac "supported_format" value (base64 of "WxH 1.000-30.000… cs subtype").
bool parseMacFormat(const QString &token, int &w, int &h, QVector<QPair<double, double>> &ranges);
// Standard rates (24, 25, 29.97, 30, 48, 50, 59.94, 60, 100, 120, 240) inside the ranges.
QVector<Rate> ratesInRanges(const QVector<QPair<double, double>> &ranges);
// Merges formats of the same size (Mac lists one per pixel format).
QVector<Mode> merge(QVector<Mode> list);
}
