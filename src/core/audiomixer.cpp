#include "audiomixer.h"
#include "phonecam.h"
#include "guests.h"
#include "ui/i18n.h"
#include "sourcecatalog.h"
#include "deskinput.h"
#include "studio.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <cstring>

// Channel 0 is the program; microphones use 1..kMaxMics.
static constexpr int kFirstMicChannel = 1;
static constexpr int kMaxMics = 40;

static const char *kEffectIds[] = {"noise_suppress_filter_v2", "compressor_filter", "noise_gate_filter"};
static const char *kEffectNames[] = {"StudioSpace · Débruiteur", "StudioSpace · Compresseur",
				     "StudioSpace · Porte de bruit"};

AudioMixer::AudioMixer(Studio *studio, QObject *parent) : QObject(parent), m_studio(studio)
{
	connect(studio, &Studio::shotsChanged, this, &AudioMixer::changed);
	connect(this, &AudioMixer::changed, this, &AudioMixer::applyTracks);
	obs_add_raw_audio_callback(0, nullptr, &AudioMixer::onMix, this);
	s_instance = this;
}

AudioMixer::~AudioMixer()
{
	if (s_instance == this)
		s_instance = nullptr;
	obs_remove_raw_audio_callback(0, &AudioMixer::onMix, this);
	for (int i = 0; i < m_mics.size(); ++i) {
		obs_set_output_source(kFirstMicChannel + i, nullptr);
		obs_source_release(m_mics[i]);
	}
}

void AudioMixer::onMix(void *param, size_t, struct audio_data *data)
{
	// Planar float, stereo: the loudest sample of this block, in dB.
	auto *self = static_cast<AudioMixer *>(param);
	float peak = 0.0f;
	for (int ch = 0; ch < 2; ++ch) {
		const float *s = reinterpret_cast<const float *>(data->data[ch]);
		if (!s)
			continue;
		for (uint32_t i = 0; i < data->frames; ++i)
			peak = std::max(peak, std::fabs(s[i]));
	}
	self->m_masterDb = peak > 0.0f ? 20.0f * std::log10(peak) : -100.0f;
}

bool AudioMixer::addMic(const QString &name, const QString &deviceId)
{
	if (m_mics.size() >= kMaxMics)
		return false;
	const SourceCategory c = catalog::micCategory();
	if (c.sourceId.isEmpty())
		return false;
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "device_id", deviceId.toUtf8().constData());
	obs_source_t *src = obs_source_create(c.sourceId.toUtf8().constData(), name.toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	if (!src)
		return false;
	// A voice usually wants the noise removed: on by default, one click to remove.
	setEffect(src, Denoise, true);
	attachMic(src);
	emit changed();
	return true;
}

// Camera sound ----------------------------------------------------------

static const char *kCameraOf = "studiospace_camera_of"; // private setting: uuid of the camera

static QString cameraUuid(obs_source_t *camera)
{
	const char *u = camera ? obs_source_get_uuid(camera) : nullptr;
	return QString::fromUtf8(u ? u : "");
}

obs_source_t *AudioMixer::cameraMic(obs_source_t *camera) const
{
	const QString uuid = cameraUuid(camera);
	if (uuid.isEmpty())
		return nullptr;
	// A phone camera: its voice comes through the same call (same room).
	if (QString(obs_source_get_id(camera)) == guests::kVideoId) {
		obs_data_t *cs = obs_source_get_settings(camera);
		const QString room = QString::fromUtf8(obs_data_get_string(cs, "room"));
		obs_data_release(cs);
		for (obs_source_t *m : m_mics) {
			if (!isGuest(m))
				continue;
			obs_data_t *ms = obs_source_get_settings(m);
			const bool same = !room.isEmpty() && room == QString::fromUtf8(obs_data_get_string(ms, "room"));
			obs_data_release(ms);
			if (same)
				return m;
		}
	}
	for (obs_source_t *m : m_mics) {
		obs_data_t *p = obs_source_get_private_settings(m);
		const bool mine = uuid == QString::fromUtf8(obs_data_get_string(p, kCameraOf));
		obs_data_release(p);
		if (mine)
			return m;
	}
	return nullptr;
}

bool AudioMixer::cameraSoundOn(obs_source_t *camera) const
{
	if (!camera)
		return false;
	if (obs_source_t *m = cameraMic(camera))
		return !obs_source_muted(m);
	return (obs_source_get_output_flags(camera) & OBS_SOURCE_AUDIO) && !obs_source_muted(camera);
}

static QStringList nameWords(const QString &text)
{
	static const QStringList generic = {"camera", "caméra", "cam", "webcam", "video", "vidéo", "usb", "hd",
					    "pro", "the", "de", "du", "la", "le", "les", "micro", "microphone",
					    "mic", "audio", "input", "entrée", "capture", "device", "fhd", "uhd"};
	QStringList out;
	for (QString w : text.toLower().split(QRegularExpression("[^\\p{L}\\p{N}]+"), Qt::SkipEmptyParts)) {
		if (w.size() >= 3 && !generic.contains(w))
			out << w;
	}
	return out;
}

QString AudioMixer::matchingMic(obs_source_t *camera, QString *name)
{
	if (!camera)
		return {};
	obs_data_t *d = obs_source_get_settings(camera);
	QString text = QString::fromUtf8(obs_source_get_name(camera));
	for (const char *k : {"device_name", "video_device_id", "device"})
		text += " " + QString::fromUtf8(obs_data_get_string(d, k)).section(':', 0, 0);
	obs_data_release(d);
	const QStringList cam = nameWords(text);
	int best = 0;
	QString found;
	for (const SourceDevice &m : catalog::devices(catalog::micCategory())) {
		int score = 0;
		for (const QString &w : nameWords(m.name))
			score += cam.contains(w);
		if (score > best) {
			best = score;
			found = m.value;
			if (name)
				*name = m.name;
		}
	}
	return found;
}

bool AudioMixer::setCameraSound(obs_source_t *camera, bool on, const QString &micDevice, const QString &micName)
{
	if (!camera)
		return false;
	const bool own = obs_source_get_output_flags(camera) & OBS_SOURCE_AUDIO;
	if (own)
		obs_source_set_muted(camera, !on);
	obs_source_t *mic = cameraMic(camera);
	if (!mic && on && QString(obs_source_get_id(camera)) == guests::kVideoId) {
		obs_data_t *cs = obs_source_get_settings(camera);
		const QString room = QString::fromUtf8(obs_data_get_string(cs, "room"));
		obs_data_release(cs);
		const QString name = QString(T("%1 · son")).arg(QString::fromUtf8(obs_source_get_name(camera)));
		if (!room.isEmpty() && addGuestAudio(name, room))
			mic = cameraMic(camera);
	}
	if (!mic && on) {
		QString device = micDevice, label = micName;
		if (device.isEmpty())
			device = matchingMic(camera, &label);
		if (!device.isEmpty()) {
			const QString name = QString(T("%1 · son")).arg(QString::fromUtf8(obs_source_get_name(camera)));
			if (addMic(name, device) && !m_mics.isEmpty()) {
				mic = m_mics.last();
				obs_data_t *p = obs_source_get_private_settings(mic);
				obs_data_set_string(p, kCameraOf, cameraUuid(camera).toUtf8().constData());
				obs_data_release(p);
				// A camera microphone is not a voice microphone: no noise removal by default.
				setEffect(mic, Denoise, false);
			}
		}
	}
	if (mic)
		obs_source_set_muted(mic, !on);
	emit changed();
	return mic || own || !on;
}

bool AudioMixer::addComputerSound()
{
	if (m_mics.size() >= kMaxMics)
		return false;
	const SourceCategory c = catalog::computerSoundCategory();
	if (c.kind == SourceCategory::Unavailable)
		return false;
	obs_data_t *d = catalog::computerSoundSettings(c);
	obs_source_t *src = obs_source_create(c.sourceId.toUtf8().constData(), T("Son de l'ordinateur").toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	if (!src)
		return false;
	attachMic(src);
	emit changed();
	return true;
}

bool AudioMixer::addAppSound(const QString &name, const QString &value)
{
	if (m_mics.size() >= kMaxMics)
		return false;
	const SourceCategory c = catalog::appSoundCategory();
	if (c.kind == SourceCategory::Unavailable)
		return false;
	obs_data_t *d = catalog::settingsFor(c, value);
	obs_source_t *src = obs_source_create(c.sourceId.toUtf8().constData(), name.toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	if (!src)
		return false;
	attachMic(src);
	applyPriorities();
	emit changed();
	return true;
}

bool AudioMixer::mono(obs_source_t *s) { return obs_source_get_flags(s) & OBS_SOURCE_FLAG_FORCE_MONO; }

void AudioMixer::setMono(obs_source_t *s, bool on)
{
	uint32_t f = obs_source_get_flags(s);
	f = on ? (f | OBS_SOURCE_FLAG_FORCE_MONO) : (f & ~uint32_t(OBS_SOURCE_FLAG_FORCE_MONO));
	obs_source_set_flags(s, f);
}

float AudioMixer::balance(obs_source_t *s) { return obs_source_get_balance_value(s); }
void AudioMixer::setBalance(obs_source_t *s, float v) { obs_source_set_balance_value(s, std::clamp(v, 0.f, 1.f)); }

bool AudioMixer::priority(obs_source_t *s)
{
	obs_data_t *p = obs_source_get_private_settings(s);
	const bool on = obs_data_get_bool(p, "studiospace_priorite");
	obs_data_release(p);
	return on;
}

void AudioMixer::setPriority(obs_source_t *s, bool on)
{
	obs_data_t *p = obs_source_get_private_settings(s);
	obs_data_set_bool(p, "studiospace_priorite", on);
	obs_data_release(p);
	applyPriorities();
	emit changed();
}

static const char *kDuckPrefix = "StudioSpace · Priorité · ";

void AudioMixer::applyPriorities()
{
	const QVector<Strip> all = strips();
	QVector<obs_source_t *> voices;
	for (const Strip &st : all)
		if (priority(st.source))
			voices << st.source;
	for (const Strip &st : all) {
		// Remove the old ducking filters, then add one per priority voice.
		QVector<obs_source_t *> old;
		obs_source_enum_filters(
			st.source,
			[](obs_source_t *, obs_source_t *f, void *pp) {
				if (QString::fromUtf8(obs_source_get_name(f)).startsWith(QString::fromUtf8(kDuckPrefix)))
					static_cast<QVector<obs_source_t *> *>(pp)->append(f);
			},
			&old);
		for (obs_source_t *f : old)
			obs_source_filter_remove(st.source, f);
		if (voices.contains(st.source))
			continue;
		for (obs_source_t *v : voices) {
			obs_data_t *d = obs_data_create();
			obs_data_set_double(d, "ratio", 8.0);
			obs_data_set_double(d, "threshold", -38.0);
			obs_data_set_int(d, "attack_time", 8);
			obs_data_set_int(d, "release_time", 450);
			obs_data_set_double(d, "output_gain", 0.0);
			obs_data_set_string(d, "sidechain_source", obs_source_get_name(v));
			const QByteArray n = (QString::fromUtf8(kDuckPrefix) + QString::fromUtf8(obs_source_get_name(v))).toUtf8();
			if (obs_source_t *f = obs_source_create_private("compressor_filter", n.constData(), d)) {
				obs_source_filter_add(st.source, f);
				obs_source_release(f);
			}
			obs_data_release(d);
		}
	}
}

bool AudioMixer::addGuestAudio(const QString &name, const QString &room)
{
	if (m_mics.size() >= kMaxMics)
		return false;
	for (obs_source_t *m : m_mics)
		if (isGuest(m)) {
			obs_data_t *s = obs_source_get_settings(m);
			const bool same = room == QString::fromUtf8(obs_data_get_string(s, "room"));
			obs_data_release(s);
			if (same)
				return true;
		}
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "room", room.toUtf8().constData());
	obs_source_t *src = obs_source_create(guests::kAudioId, name.toUtf8().constData(), d, nullptr);
	obs_data_release(d);
	if (!src)
		return false;
	attachMic(src);
	emit changed();
	return true;
}

bool AudioMixer::isGuest(obs_source_t *s)
{
	return s && QString(obs_source_get_id(s)) == guests::kAudioId;
}

int AudioMixer::addDeskInputs(const QString &device, const QVector<int> &channels, bool stereo)
{
	int added = 0;
	for (int ch : channels) {
		if (m_mics.size() >= kMaxMics)
			break;
		const QString name = stereo ? QString(T("Entrées %1-%2")).arg(ch + 1).arg(ch + 2)
					    : QString(T("Entrée %1")).arg(ch + 1);
		if (obs_source_t *src = desk::createInput(name, device, ch, stereo)) {
			attachMic(src);
			++added;
		}
	}
	if (added)
		emit changed();
	return added;
}

int AudioMixer::track(obs_source_t *s)
{
	obs_data_t *p = obs_source_get_private_settings(s);
	const int t = int(obs_data_get_int(p, "studiospace_piste"));
	obs_data_release(p);
	return t >= 2 && t <= kMaxTrack ? t : 0;
}

void AudioMixer::setTrack(obs_source_t *s, int t)
{
	obs_data_t *p = obs_source_get_private_settings(s);
	obs_data_set_int(p, "studiospace_piste", t);
	obs_data_release(p);
	applyTracks();
	emit changed();
}

uint32_t AudioMixer::usedTracks() const
{
	uint32_t mask = 1;
	for (const Strip &st : strips())
		if (const int t = track(st.source))
			mask |= 1u << (t - 1);
	return mask;
}

void AudioMixer::applyTracks()
{
	// Every strip is in the mix (track 1); a separate track gets that strip only.
	for (const Strip &st : strips()) {
		const int t = track(st.source);
		const uint32_t retour = isGuest(st.source) ? 0u : 1u << guests::kReturnMix;
		obs_source_set_audio_mixers(st.source, 1u | (t ? 1u << (t - 1) : 0u) | retour);
	}
}

void AudioMixer::attachMic(obs_source_t *src)
{
	m_mics.push_back(src);
	reassignChannels();
}

void AudioMixer::removeMic(int i)
{
	if (i < 0 || i >= m_mics.size())
		return;
	obs_set_output_source(kFirstMicChannel + int(m_mics.size()) - 1, nullptr);
	obs_source_t *src = m_mics.takeAt(i);
	reassignChannels();
	obs_source_remove(src);
	obs_source_release(src);
	emit changed();
}

void AudioMixer::reassignChannels()
{
	for (int i = 0; i < m_mics.size(); ++i)
		obs_set_output_source(kFirstMicChannel + i, m_mics[i]);
}

static bool isCameraMic(obs_source_t *s)
{
	obs_data_t *p = obs_source_get_private_settings(s);
	const bool yes = *obs_data_get_string(p, "studiospace_camera_of") != 0;
	obs_data_release(p);
	return yes;
}

QVector<AudioMixer::Strip> AudioMixer::strips() const
{
	QVector<Strip> out;
	for (int i = 0; i < m_mics.size(); ++i)
		out << Strip{m_mics[i], QString::fromUtf8(obs_source_get_name(m_mics[i])),
			     QString(obs_source_get_id(m_mics[i])) == "studiospace_desk_input" ? T("Console numérique")
			     : isGuest(m_mics[i])                                                ? T("Invité")
			     : isCameraMic(m_mics[i])                                            ? T("Son de caméra")
			     : QString(obs_source_get_id(m_mics[i])).contains("output_capture") ||
					     QString(obs_source_get_id(m_mics[i])) == "sck_audio_capture"
				     ? T("Ordinateur")
				     : T("Micro"),
			     i};
	QVector<obs_source_t *> seen;
	for (const Shot &s : m_studio->shots()) {
		// One strip per input, even when several shots (views, compositions) use it.
		if (!s.input || seen.contains(s.input) || !(obs_source_get_output_flags(s.input) & OBS_SOURCE_AUDIO))
			continue;
		seen << s.input;
		out << Strip{s.input, s.name, T("Suit l'image"), -1};
	}
	return out;
}

float AudioMixer::volumeDb(obs_source_t *s)
{
	const float mul = obs_source_get_volume(s);
	return mul > 0.0f ? obs_mul_to_db(mul) : -100.0f;
}

void AudioMixer::setVolumeDb(obs_source_t *s, float db)
{
	obs_source_set_volume(s, db <= -60.0f ? 0.0f : obs_db_to_mul(db));
}

bool AudioMixer::listening(obs_source_t *s)
{
	return obs_source_get_monitoring_type(s) != OBS_MONITORING_TYPE_NONE;
}

void AudioMixer::setListening(obs_source_t *s, bool on)
{
	obs_source_set_monitoring_type(s, on ? OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT : OBS_MONITORING_TYPE_NONE);
}

bool AudioMixer::hasEffect(obs_source_t *s, Effect e)
{
	obs_source_t *f = obs_source_get_filter_by_name(s, kEffectNames[e]);
	const bool on = f && obs_source_enabled(f);
	obs_source_release(f);
	return on;
}

void AudioMixer::setEffect(obs_source_t *s, Effect e, bool on)
{
	obs_source_t *f = obs_source_get_filter_by_name(s, kEffectNames[e]);
	if (!f && on) {
		obs_data_t *d = obs_data_create();
		switch (e) {
		case Denoise:
			obs_data_set_string(d, "method", "rnnoise");
			break;
		case Compressor:
			obs_data_set_double(d, "ratio", 4.0);
			obs_data_set_double(d, "threshold", -20.0);
			obs_data_set_double(d, "output_gain", 4.0);
			break;
		case Gate:
			obs_data_set_double(d, "open_threshold", -32.0);
			obs_data_set_double(d, "close_threshold", -40.0);
			break;
		default:
			break;
		}
		f = obs_source_create_private(kEffectIds[e], kEffectNames[e], d);
		obs_data_release(d);
		if (!f)
			return;
		obs_source_filter_add(s, f);
	}
	if (f)
		obs_source_set_enabled(f, on);
	obs_source_release(f);
}

QVector<AudioMixer::ExtraEffect> AudioMixer::extraEffects()
{
	return {{"basic_eq_filter", "StudioSpace · Clarté", T("Clarté de la voix (égaliseur)")},
		{"limiter_filter", "StudioSpace · Limiteur", T("Limiteur (jamais de saturation)")},
		{"expander_filter", "StudioSpace · Expandeur", T("Expandeur (réduit le bruit de fond)")},
		{"gain_filter", "StudioSpace · Gain", T("Gain +6 dB (micro trop faible)")}};
}

bool AudioMixer::hasExtra(obs_source_t *s, const ExtraEffect &e)
{
	obs_source_t *f = obs_source_get_filter_by_name(s, e.name);
	const bool on = f && obs_source_enabled(f);
	obs_source_release(f);
	return on;
}

void AudioMixer::setExtra(obs_source_t *s, const ExtraEffect &e, bool on)
{
	obs_source_t *f = obs_source_get_filter_by_name(s, e.name);
	if (!f && on) {
		obs_data_t *d = obs_data_create();
		if (strcmp(e.id, "basic_eq_filter") == 0) {
			obs_data_set_double(d, "low", -3.0); // less rumble
			obs_data_set_double(d, "mid", 1.0);
			obs_data_set_double(d, "high", 3.0); // more presence
		} else if (strcmp(e.id, "limiter_filter") == 0) {
			obs_data_set_double(d, "threshold", -3.0);
		} else if (strcmp(e.id, "gain_filter") == 0) {
			obs_data_set_double(d, "db", 6.0);
		}
		f = obs_source_create_private(e.id, e.name, d);
		obs_data_release(d);
		if (!f)
			return;
		obs_source_filter_add(s, f);
	}
	if (f)
		obs_source_set_enabled(f, on);
	obs_source_release(f);
}

QVector<QPair<QString, QString>> AudioMixer::vstPlugins()
{
	QVector<QPair<QString, QString>> out;
	obs_properties_t *props = obs_get_source_properties("vst_filter");
	if (!props)
		return out;
	if (obs_property_t *p = obs_properties_get(props, "plugin_path"))
		for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
			const char *path = obs_property_list_item_string(p, i);
			if (path && *path)
				out.append({QString::fromUtf8(obs_property_list_item_name(p, i)), QString::fromUtf8(path)});
		}
	obs_properties_destroy(props);
	return out;
}

QVector<obs_source_t *> AudioMixer::vstFilters(obs_source_t *s)
{
	QVector<obs_source_t *> out;
	obs_source_enum_filters(
		s,
		[](obs_source_t *, obs_source_t *f, void *p) {
			if (strcmp(obs_source_get_id(f), "vst_filter") == 0)
				static_cast<QVector<obs_source_t *> *>(p)->append(f);
		},
		&out);
	return out;
}

bool AudioMixer::addVst(obs_source_t *s, const QString &name, const QString &path)
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "plugin_path", path.toUtf8().constData());
	obs_source_t *f = obs_source_create_private("vst_filter", ("VST · " + name).toUtf8().constData(), d);
	obs_data_release(d);
	if (!f)
		return false;
	obs_source_filter_add(s, f);
	openVst(f);
	obs_source_release(f);
	return true;
}

void AudioMixer::openVst(obs_source_t *filter)
{
	obs_properties_t *props = obs_source_properties(filter);
	if (!props)
		return;
	if (obs_property_t *p = obs_properties_get(props, "open_vst_settings"))
		obs_property_button_clicked(p, filter);
	obs_properties_destroy(props);
}

QString AudioMixer::effectLabel(Effect e)
{
	switch (e) {
	case Denoise:
		return T("Débruiteur");
	case Compressor:
		return T("Compresseur");
	case Gate:
		return T("Porte");
	default:
		return {};
	}
}

bool AudioMixer::save(const QString &path) const
{
	obs_data_t *root = obs_data_create();
	obs_data_array_t *arr = obs_data_array_create();
	for (obs_source_t *m : m_mics) {
		obs_data_t *d = obs_save_source(m);
		obs_data_array_push_back(arr, d);
		obs_data_release(d);
	}
	obs_data_set_array(root, "mics", arr);
	obs_data_array_release(arr);
	QDir().mkpath(QFileInfo(path).absolutePath());
	const bool ok = obs_data_save_json_safe(root, path.toUtf8().constData(), "tmp", "bak");
	obs_data_release(root);
	return ok;
}

bool AudioMixer::load(const QString &path)
{
	obs_data_t *root = obs_data_create_from_json_file_safe(path.toUtf8().constData(), "bak");
	if (!root)
		return false;
	obs_data_array_t *arr = obs_data_get_array(root, "mics");
	for (size_t i = 0; i < obs_data_array_count(arr); ++i) {
		obs_data_t *d = obs_data_array_item(arr, i);
		phonecam::parkOnLoad(d); // the iPhone's microphone opens only when asked
		if (obs_source_t *src = obs_load_source(d))
			attachMic(src);
		obs_data_release(d);
	}
	obs_data_array_release(arr);
	obs_data_release(root);
	emit changed();
	return true;
}
