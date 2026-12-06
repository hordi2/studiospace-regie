#include "ptz.h"
#include "ndi.h"
#include <QUdpSocket>
#include <cmath>

Ptz::Ptz(QObject *parent) : QObject(parent), m_udp(new QUdpSocket(this)) {}

bool Ptz::isNdi(obs_source_t *camera)
{
	return camera && QString(obs_source_get_id(camera)) == "studiospace_ndi";
}

PtzSettings Ptz::settings(obs_source_t *camera)
{
	PtzSettings s;
	if (!camera)
		return s;
	obs_data_t *p = obs_source_get_private_settings(camera);
	s.protocol = PtzSettings::Protocol(obs_data_get_int(p, "ptz_protocol"));
	s.host = QString::fromUtf8(obs_data_get_string(p, "ptz_host"));
	if (const int port = int(obs_data_get_int(p, "ptz_port")))
		s.port = port;
	obs_data_release(p);
	if (s.protocol == PtzSettings::None && isNdi(camera))
		s.protocol = PtzSettings::Ndi;
	return s;
}

void Ptz::setSettings(obs_source_t *camera, const PtzSettings &s)
{
	obs_data_t *p = obs_source_get_private_settings(camera);
	obs_data_set_int(p, "ptz_protocol", s.protocol);
	obs_data_set_string(p, "ptz_host", s.host.toUtf8().constData());
	obs_data_set_int(p, "ptz_port", s.port);
	obs_data_release(p);
}

int Ptz::shotPreset(obs_source_t *camera, const QString &shot)
{
	if (!camera)
		return -1;
	obs_data_t *p = obs_source_get_private_settings(camera);
	obs_data_t *m = obs_data_get_obj(p, "ptz_shot_presets");
	const QByteArray key = shot.toUtf8();
	const int n = m && obs_data_has_user_value(m, key.constData()) ? int(obs_data_get_int(m, key.constData())) : -1;
	obs_data_release(m);
	obs_data_release(p);
	return n;
}

void Ptz::setShotPreset(obs_source_t *camera, const QString &shot, int preset)
{
	if (!camera)
		return;
	obs_data_t *p = obs_source_get_private_settings(camera);
	obs_data_t *m = obs_data_get_obj(p, "ptz_shot_presets");
	if (!m)
		m = obs_data_create();
	const QByteArray key = shot.toUtf8();
	if (preset < 0)
		obs_data_unset_user_value(m, key.constData());
	else
		obs_data_set_int(m, key.constData(), preset);
	obs_data_set_obj(p, "ptz_shot_presets", m);
	obs_data_release(m);
	obs_data_release(p);
}

bool Ptz::controllable(obs_source_t *camera)
{
	const PtzSettings s = settings(camera);
	return s.protocol == PtzSettings::Ndi || (s.protocol != PtzSettings::None && !s.host.isEmpty());
}

void Ptz::setCamera(obs_source_t *camera)
{
	m_settings = settings(camera);
	m_ndiName.clear();
	if (m_settings.protocol == PtzSettings::Ndi && camera) {
		obs_data_t *d = obs_source_get_settings(camera);
		m_ndiName = QString::fromUtf8(obs_data_get_string(d, "ndi_source_name"));
		obs_data_release(d);
	}
}

// VISCA: pan speed 1..0x18, tilt 1..0x14; direction 1 = left/up, 2 = right/down, 3 = stop.
QByteArray Ptz::viscaMove(float pan, float tilt)
{
	const auto speed = [](float v, int max) { return char(std::clamp(int(std::lround(std::fabs(v) * max)), 1, max)); };
	const char px = pan < -0.01f ? 1 : pan > 0.01f ? 2 : 3;
	const char ty = tilt > 0.01f ? 1 : tilt < -0.01f ? 2 : 3;
	return QByteArray::fromRawData("\x81\x01\x06\x01", 4) + speed(pan, 0x18) + speed(tilt, 0x14) + px + ty + '\xFF';
}

QByteArray Ptz::viscaZoom(float speed)
{
	const char p = char(std::clamp(int(std::lround(std::fabs(speed) * 7)), 0, 7));
	const char z = speed > 0.01f ? char(0x20 | p) : speed < -0.01f ? char(0x30 | p) : 0x00;
	return QByteArray::fromRawData("\x81\x01\x04\x07", 4) + z + '\xFF';
}

QByteArray Ptz::viscaPreset(int n, bool store)
{
	return QByteArray::fromRawData("\x81\x01\x04\x3F", 4) + char(store ? 0x01 : 0x02) + char(n & 0x7F) + '\xFF';
}

QByteArray Ptz::viscaAutoFocus() { return QByteArray::fromRawData("\x81\x01\x04\x38\x02\xFF", 6); }

void Ptz::sendVisca(const QByteArray &cmd)
{
	if (m_settings.host.isEmpty())
		return;
	QByteArray packet;
	if (m_settings.protocol == PtzSettings::ViscaIp) {
		// Sony VISCA over IP: 8-byte header (type 0x0100 = command, length, sequence).
		packet.append('\x01').append('\x00');
		packet.append(char((cmd.size() >> 8) & 0xFF)).append(char(cmd.size() & 0xFF));
		const quint32 seq = ++m_seq;
		for (int shift : {24, 16, 8, 0})
			packet.append(char((seq >> shift) & 0xFF));
	}
	packet.append(cmd);
	m_udp->writeDatagram(packet, QHostAddress(m_settings.host), quint16(m_settings.port));
}

void Ptz::move(float pan, float tilt)
{
	if (m_settings.protocol == PtzSettings::Ndi)
		ndi::ptzMove(m_ndiName, pan, tilt);
	else
		sendVisca(viscaMove(pan, tilt));
}

void Ptz::zoom(float speed)
{
	if (m_settings.protocol == PtzSettings::Ndi)
		ndi::ptzZoom(m_ndiName, speed);
	else
		sendVisca(viscaZoom(speed));
}

void Ptz::preset(int n, bool store)
{
	if (m_settings.protocol == PtzSettings::Ndi)
		ndi::ptzPreset(m_ndiName, n, store);
	else
		sendVisca(viscaPreset(n, store));
}

void Ptz::autoFocus()
{
	if (m_settings.protocol == PtzSettings::Ndi)
		ndi::ptzAutoFocus(m_ndiName);
	else
		sendVisca(viscaAutoFocus());
}
