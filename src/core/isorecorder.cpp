#include "isorecorder.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "studio.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <algorithm>

IsoRecorder::IsoRecorder(Studio *studio, Broadcaster *broadcaster, QObject *parent)
	: QObject(parent), m_studio(studio), m_broadcaster(broadcaster)
{
	m_enabled = appsettings::get("montage/iso", true).toBool();
	connect(m_broadcaster, &Broadcaster::stateChanged, this, &IsoRecorder::onRecordingState);
	connect(m_studio, &Studio::programStarting, this, &IsoRecorder::logProgram);
}

IsoRecorder::~IsoRecorder()
{
	for (Angle &a : m_angles) {
		if (a.output && obs_output_active(a.output))
			obs_output_force_stop(a.output);
		release(a);
	}
}

QString IsoRecorder::logFileFor(const QString &recording)
{
	const QFileInfo fi(recording);
	return fi.absolutePath() + "/" + fi.completeBaseName() + ".iso.json";
}

void IsoRecorder::setEnabled(bool on)
{
	if (on == m_enabled)
		return;
	m_enabled = on;
	appsettings::set("montage/iso", on);
	emit changed();
}

void IsoRecorder::onRecordingState()
{
	const QString rec = m_broadcaster->recording() ? m_broadcaster->lastRecording() : QString();
	if (rec == m_recording)
		return;
	if (!m_recording.isEmpty())
		stop();
	if (!rec.isEmpty())
		start(rec);
}

int IsoRecorder::angleOf(obs_source_t *input) const
{
	for (int i = 0; i < m_angles.size(); ++i)
		if (m_angles[i].input == input)
			return i;
	return -1;
}

static QString fileSafe(QString s)
{
	static const QString bad = QStringLiteral("\\/:*?\"<>|");
	for (QChar &c : s)
		if (bad.contains(c) || c < QChar(32))
			c = '-';
	return s.trimmed().left(40);
}

void IsoRecorder::start(const QString &recording)
{
	m_recording = recording;
	m_logFile = logFileFor(recording);
	m_programme = QJsonArray();
	m_endMs = 0;
	m_enabled = appsettings::get("montage/iso", true).toBool(); // may be changed in Diffusion
	obs_video_info ovi = {};
	if (!m_enabled || !obs_get_video_info(&ovi)) {
		emit changed();
		return;
	}
	obs_encoder_t *aenc = m_broadcaster->recordAudioEncoder();
	// Each input shown alone by a shot is an angle (compositions are rebuilt
	// from the programme file).
	QVector<obs_source_t *> inputs;
	for (const Shot &s : m_studio->shots())
		if (s.input && s.layout.kind == "single" && !inputs.contains(s.input) && inputs.size() < kMaxAngles)
			inputs.push_back(s.input);
	const QFileInfo fi(recording);
	const int kbps = std::max(m_broadcaster->videoKbps() * 2, 12000);
	for (obs_source_t *input : inputs) {
		Angle a;
		a.input = input;
		a.name = QString::fromUtf8(obs_source_get_name(input));
		a.file = QString("%1/%2 ISO %3 %4.mkv")
				 .arg(fi.absolutePath(), fi.completeBaseName())
				 .arg(m_angles.size() + 1)
				 .arg(fileSafe(a.name));
		// The camera alone, fitted in the canvas, in its own picture.
		a.scene = obs_scene_create_private("StudioSpace ISO");
		obs_sceneitem_t *item = obs_scene_add(a.scene, input);
		if (item) {
			obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
			const vec2 b = {float(ovi.base_width), float(ovi.base_height)};
			obs_sceneitem_set_bounds(item, &b);
			obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
		}
		obs_video_info iso = ovi;
		iso.output_format = VIDEO_FORMAT_NV12;
		iso.colorspace = VIDEO_CS_709;
		iso.range = VIDEO_RANGE_PARTIAL;
		a.view = obs_view_create();
		obs_view_set_source(a.view, 0, obs_scene_get_source(a.scene));
		a.video = obs_view_add2(a.view, &iso);
		if (a.video)
			a.venc = m_broadcaster->createRecordVideoEncoder(QString("StudioSpace ISO %1").arg(m_angles.size() + 1),
									 a.video, kbps);
		if (a.venc) {
			obs_data_t *s = obs_data_create();
			obs_data_set_string(s, "path", a.file.toUtf8().constData());
			a.output = obs_output_create("ffmpeg_muxer", "StudioSpace ISO", s, nullptr);
			obs_data_release(s);
		}
		if (a.output) {
			obs_output_set_video_encoder(a.output, a.venc);
			// The programme sound is in every file: sync reference and
			// sound of the angle when it is used alone.
			if (aenc)
				obs_output_set_audio_encoder(a.output, aenc, 0);
		}
		if (!a.output || !obs_output_start(a.output)) {
			release(a);
			continue;
		}
		// About where the file starts; the editing studio refines it with the sound.
		a.offsetMs = m_broadcaster->recordMs();
		m_angles.push_back(a);
	}
	// What is on air when the recording starts.
	if (m_studio->program() >= 0)
		logProgram(m_studio->program(), "cut", 0);
	else
		writeLog();
	emit changed();
}

void IsoRecorder::stop()
{
	m_endMs = m_broadcaster->recordMs();
	if (m_endMs <= 0 && !m_programme.isEmpty())
		m_endMs = qint64(m_programme.last().toObject().value("ms").toDouble());
	writeLog();
	for (Angle &a : m_angles)
		if (a.output && obs_output_active(a.output))
			obs_output_stop(a.output);
	// The files are closed in the background: free the pictures a bit later.
	QVector<Angle> old = m_angles;
	m_angles.clear();
	QTimer::singleShot(4000, this, [this, old]() mutable {
		for (Angle &a : old)
			release(a);
	});
	m_recording.clear();
	emit changed();
}

void IsoRecorder::release(Angle &a)
{
	if (a.output) {
		if (obs_output_active(a.output))
			obs_output_force_stop(a.output);
		obs_output_release(a.output);
	}
	if (a.venc)
		obs_encoder_release(a.venc);
	if (a.view) {
		if (a.video)
			obs_view_remove(a.view);
		obs_view_set_source(a.view, 0, nullptr);
		obs_view_destroy(a.view);
	}
	if (a.scene)
		obs_scene_release(a.scene);
	a = Angle();
}

void IsoRecorder::logProgram(int shot, const QString &transition, int durationMs)
{
	if (m_recording.isEmpty() || shot < 0 || shot >= m_studio->shots().size())
		return;
	const Shot &s = m_studio->shots()[shot];
	QJsonObject e{{"ms", double(m_broadcaster->recordMs())},
		      {"plan", s.name},
		      {"type", s.layout.kind},
		      {"angle", s.layout.kind == "single" ? angleOf(s.input) : -1},
		      {"transition", transition},
		      {"duree", durationMs}};
	if (s.layout.kind == "single")
		e["vue"] = QJsonObject{{"zoom", s.layout.zoom}, {"cx", s.layout.cx}, {"cy", s.layout.cy}};
	m_programme.push_back(e);
	writeLog();
}

void IsoRecorder::writeLog()
{
	if (m_logFile.isEmpty())
		return;
	QJsonArray angles;
	for (const Angle &a : m_angles)
		angles.push_back(QJsonObject{{"nom", a.name},
					     {"fichier", QFileInfo(a.file).fileName()},
					     {"decalage", double(a.offsetMs)}});
	QJsonObject root{{"programme_fichier", QFileInfo(m_recording.isEmpty() ? m_logFile : m_recording).fileName()},
			 {"angles", angles},
			 {"programme", m_programme}};
	if (m_endMs > 0)
		root["fin"] = double(m_endMs);
	QSaveFile f(m_logFile);
	if (f.open(QIODevice::WriteOnly)) {
		f.write(QJsonDocument(root).toJson());
		f.commit();
	}
}
