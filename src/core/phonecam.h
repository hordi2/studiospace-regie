#pragma once
#include <obs.h>
#include <QString>

class QObject;

// An iPhone / iPad used as a camera (Continuity Camera, or by cable) on Mac.
// macOS switches the phone into "camera of the Mac" as soon as an app holds
// it open, and the camera module of libobs (as in OBS) reopens a saved device
// the instant it comes back in range: walking near the Mac with the régie
// open was enough to take the phone. So the régie keeps a phone "parked"
// (no device open, its id kept aside) and opens it only when asked:
//  - at start, a saved phone camera is parked before its source is created
//    (parkOnLoad), so opening the régie does not take the phone;
//  - when the phone goes away, it is parked again (startWatcher), so coming
//    back near the Mac does not take it either;
//  - "Connecter l'iPhone" on its tile or in the sources (connect()) opens it,
//    and choosing it in « Ajouter une source » opens it as before.
// The iPhone's microphone gets the same (it wakes the phone too), and follows
// its camera: connected with it, let go with it.
// Other cameras and microphones (USB-C, HDMI boxes, built-in) are left as they are.
namespace phonecam {

bool isPhone(obs_source_t *src);
bool isParked(obs_source_t *src);
// Opens the phone. False when it is not near (nothing seen by macOS).
bool connect(obs_source_t *src);
// Closes the phone; it stays closed until connect().
void park(obs_source_t *src);
// One saved source ("sources" item of the project), before obs_load_source.
void parkOnLoad(obs_data_t *sourceData);
QString name(obs_source_t *src);
// Every 2 s: a connected phone that has gone is parked.
void startWatcher(QObject *parent);
// The iPhone's microphones used by the régie (they follow its camera).
void forEachPhoneMic(void (*fn)(obs_source_t *));

}
