#pragma once
#include <obs.h>
#include <QString>
#include <QVector>

// The programme sent out of a Blackmagic card (SDI or HDMI): to a big screen,
// a hardware switcher, a recorder or a TV truck. libobs' "decklink_output",
// which needs Blackmagic Desktop Video installed.
namespace sdiout {
struct Device {
	QString name, hash;
};
bool available(QString *why = nullptr);
QVector<Device> devices();
// Starts on that card, in the card mode matching the programme (1080p50…).
bool start(const QString &hash, QString *why = nullptr);
void stop();
bool active();
}
