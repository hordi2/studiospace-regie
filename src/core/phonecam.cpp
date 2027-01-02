#include "phonecam.h"
#include "platform.h"
#include "camformat.h"
#include <QByteArray>
#include <QObject>
#include <QTimer>
#include <QVector>

namespace phonecam {

namespace {
const char *kFlag = "ss_phone";          // this source films with a phone
const char *kParked = "ss_phone_device"; // id of the phone while parked
const char *kName = "ss_phone_name";

// Camera (AVFoundation, key "device") or microphone (Core Audio, key
// "device_id": the iPhone's microphone wakes the phone too).
bool isCapture(const char *id)
{
	return id && (QByteArray(id).contains("avcapture") || QByteArray(id) == "coreaudio_input_capture");
}

bool isMic(const char *id)
{
	return id && QByteArray(id) == "coreaudio_input_capture";
}

const char *keyOf(const char *id)
{
	return isMic(id) ? "device_id" : "device";
}

// What "no device" is for the module: an empty camera; for Core Audio an
// unknown id (empty would mean the default microphone of the Mac).
const char *parkedOf(const char *id)
{
	return isMic(id) ? "ss_parked" : "";
}

bool present(const char *id, const QString &device)
{
	return isMic(id) ? platform::micPresent(device) : platform::cameraPresent(device);
}

bool looksPhone(const QString &text)
{
	return text.contains("iPhone", Qt::CaseInsensitive) || text.contains("iPad", Qt::CaseInsensitive);
}

bool phoneSettings(obs_data_t *s, const char *id, const QString &sourceName)
{
	const QString device = QString::fromUtf8(obs_data_get_string(s, keyOf(id)));
	if (device == parkedOf(id) && !*obs_data_get_string(s, kParked))
		return false;
	return obs_data_get_bool(s, kFlag) || looksPhone(QString::fromUtf8(obs_data_get_string(s, "device_name"))) ||
	       looksPhone(sourceName) || (isMic(id) ? platform::isPhoneMic(device) : platform::isPhoneCamera(device));
}

// Moves "device" aside in s. Returns true when something was parked.
bool parkSettings(obs_data_t *s, const char *id, obs_data_t *out)
{
	const QString device = QString::fromUtf8(obs_data_get_string(s, keyOf(id)));
	if (device.isEmpty() || device == parkedOf(id))
		return false;
	obs_data_set_bool(out, kFlag, true);
	obs_data_set_string(out, kParked, device.toUtf8().constData());
	obs_data_set_string(out, kName, obs_data_get_string(s, "device_name"));
	obs_data_set_string(out, keyOf(id), parkedOf(id));
	return true;
}
} // namespace

bool isPhone(obs_source_t *src)
{
	if (!src || !isCapture(obs_source_get_unversioned_id(src)))
		return false;
	obs_data_t *s = obs_source_get_settings(src);
	const bool phone = phoneSettings(s, obs_source_get_unversioned_id(src), QString::fromUtf8(obs_source_get_name(src))) ||
			   *obs_data_get_string(s, kParked);
	obs_data_release(s);
	return phone;
}

bool isParked(obs_source_t *src)
{
	if (!isPhone(src))
		return false;
	obs_data_t *s = obs_source_get_settings(src);
	const char *id = obs_source_get_unversioned_id(src);
	const bool parked = *obs_data_get_string(s, kParked) && QByteArray(obs_data_get_string(s, keyOf(id))) == parkedOf(id);
	obs_data_release(s);
	return parked;
}

QString name(obs_source_t *src)
{
	obs_data_t *s = obs_source_get_settings(src);
	QString n = QString::fromUtf8(obs_data_get_string(s, kName));
	if (n.isEmpty())
		n = QString::fromUtf8(obs_data_get_string(s, "device_name"));
	obs_data_release(s);
	return n.isEmpty() ? QStringLiteral("iPhone") : n;
}

bool connect(obs_source_t *src)
{
	if (!isParked(src))
		return true;
	obs_data_t *s = obs_source_get_settings(src);
	const QString device = QString::fromUtf8(obs_data_get_string(s, kParked));
	obs_data_release(s);
	if (!present(obs_source_get_unversioned_id(src), device))
		return false;
	obs_data_t *u = obs_data_create();
	const char *id = obs_source_get_unversioned_id(src);
	obs_data_set_string(u, keyOf(id), device.toUtf8().constData());
	obs_data_set_string(u, kParked, "");
	obs_source_update(src, u);
	obs_data_release(u);
	if (isMic(id))
		return true;
	// Saved before the format choice and never connected since: 1080p now.
	obs_data_t *after = obs_source_get_settings(src);
	const bool formatDone = obs_data_get_bool(after, "ss_format");
	obs_data_release(after);
	if (!formatDone)
		camformat::applyBest(src);
	// Its microphone, if the régie uses it, comes with the camera.
	forEachPhoneMic([](obs_source_t *m) { connect(m); });
	return true;
}

void park(obs_source_t *src)
{
	if (!isPhone(src))
		return;
	obs_data_t *s = obs_source_get_settings(src);
	obs_data_t *u = obs_data_create();
	if (parkSettings(s, obs_source_get_unversioned_id(src), u))
		obs_source_update(src, u);
	obs_data_release(u);
	obs_data_release(s);
}

void parkOnLoad(obs_data_t *d)
{
	const char *id = d ? obs_data_get_string(d, "id") : nullptr;
	if (!isCapture(id))
		return;
	obs_data_t *s = obs_data_get_obj(d, "settings");
	if (!s)
		return;
	if (phoneSettings(s, id, QString::fromUtf8(obs_data_get_string(d, "name"))))
		parkSettings(s, id, s);
	obs_data_release(s);
}

void forEachPhoneMic(void (*fn)(obs_source_t *))
{
	QVector<obs_source_t *> mics;
	obs_enum_sources(
		[](void *p, obs_source_t *src) {
			if (isMic(obs_source_get_unversioned_id(src)) && isPhone(src))
				if (obs_source_t *ref = obs_source_get_ref(src))
					static_cast<QVector<obs_source_t *> *>(p)->push_back(ref);
			return true;
		},
		&mics);
	for (obs_source_t *m : mics) {
		fn(m);
		obs_source_release(m);
	}
}

void startWatcher(QObject *parent)
{
	auto *timer = new QTimer(parent);
	QObject::connect(timer, &QTimer::timeout, [] {
		// Refs taken first: obs_source_update is not called inside the enumeration.
		QVector<obs_source_t *> phones;
		obs_enum_sources(
			[](void *p, obs_source_t *src) {
				if (isPhone(src) && !isParked(src))
					if (obs_source_t *ref = obs_source_get_ref(src))
						static_cast<QVector<obs_source_t *> *>(p)->push_back(ref);
				return true;
			},
			&phones);
		for (obs_source_t *src : phones) {
			obs_data_t *s = obs_source_get_settings(src);
			const QString device = QString::fromUtf8(obs_data_get_string(s, keyOf(obs_source_get_unversioned_id(src))));
			const bool known = obs_data_get_bool(s, kFlag);
			obs_data_release(s);
			if (!device.isEmpty() && !present(obs_source_get_unversioned_id(src), device)) {
				park(src);
			} else if (!known) {
				// Remembered as a phone: parked at the next start even when far away.
				obs_data_t *u = obs_data_create();
				obs_data_set_bool(u, kFlag, true);
				obs_source_update(src, u);
				obs_data_release(u);
			}
			obs_source_release(src);
		}
	});
	timer->start(2000);
}

} // namespace phonecam
