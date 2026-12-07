#include "isorecorder.h"
#include "appsettings.h"
#include "broadcaster.h"
#include "studio.h"
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QStandardPaths>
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
	dropReplay(m_progReplay);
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
	// The programme's last seconds, for the replay on air.
	if (!m_progReplay)
		m_progReplay = makeReplay(m_broadcaster->recordVideoEncoder(), m_broadcaster->recordAudioEncoder(), -1);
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
		a.replay = makeReplay(a.venc, aenc, int(m_angles.size()));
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
	for (Angle &a : m_angles) {
		if (a.output && obs_output_active(a.output))
			obs_output_stop(a.output);
		dropReplay(a.replay);
	}
	dropReplay(m_progReplay);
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
	dropReplay(a.replay);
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

obs_output_t *IsoRecorder::makeReplay(obs_encoder_t *venc, obs_encoder_t *aenc, int angle)
{
	if (!venc || !aenc)
		return nullptr;
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/StudioSpace ralentis";
	QDir().mkpath(dir);
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "directory", dir.toUtf8().constData());
	obs_data_set_string(s, "format", QString("Ralenti %1 %CCYY-%MM-%DD %hh-%mm-%ss").arg(angle + 1).toUtf8().constData());
	obs_data_set_string(s, "extension", "mkv");
	obs_data_set_bool(s, "allow_spaces", true);
	obs_data_set_int(s, "max_time_sec", kReplaySeconds);
	obs_data_set_int(s, "max_size_mb", 1024);
	obs_output_t *o = obs_output_create("replay_buffer", "StudioSpace ralenti", s, nullptr);
	obs_data_release(s);
	if (!o)
		return nullptr;
	obs_output_set_video_encoder(o, venc);
	obs_output_set_audio_encoder(o, aenc, 0);
	if (!obs_output_start(o)) {
		obs_output_release(o);
		return nullptr;
	}
	auto *ctx = new ReplayCtx{this, angle, o};
	m_ctx.push_back(ctx);
	signal_handler_connect(obs_output_get_signal_handler(o), "saved", &IsoRecorder::onReplaySaved, ctx);
	return o;
}

void IsoRecorder::dropReplay(obs_output_t *&o)
{
	if (!o)
		return;
	for (int i = 0; i < m_ctx.size(); ++i)
		if (m_ctx[i]->out == o) {
			signal_handler_disconnect(obs_output_get_signal_handler(o), "saved", &IsoRecorder::onReplaySaved, m_ctx[i]);
			delete m_ctx[i];
			m_ctx.remove(i);
			break;
		}
	if (obs_output_active(o))
		obs_output_stop(o);
	obs_output_release(o);
	o = nullptr;
}

bool IsoRecorder::saveReplay(int angle)
{
	obs_output_t *o = angle >= 0 && angle < m_angles.size() ? m_angles[angle].replay : m_progReplay;
	if (angle >= m_angles.size())
		o = nullptr;
	if (!o || !obs_output_active(o))
		return false;
	calldata_t cd = {};
	proc_handler_call(obs_output_get_proc_handler(o), "save", &cd);
	calldata_free(&cd);
	return true;
}

// From a libobs thread, once the replay file is written.
void IsoRecorder::onReplaySaved(void *data, calldata_t *)
{
	auto *ctx = static_cast<ReplayCtx *>(data);
	calldata_t r = {};
	proc_handler_call(obs_output_get_proc_handler(ctx->out), "get_last_replay", &r);
	const QString path = QString::fromUtf8(calldata_string(&r, "path"));
	calldata_free(&r);
	IsoRecorder *self = ctx->self;
	const int angle = ctx->angle;
	QMetaObject::invokeMethod(self, [self, angle, path] { emit self->replaySaved(angle, path); }, Qt::QueuedConnection);
}

void IsoRecorder::logReplay(int angle, qint64 fromMs, int speedPercent, int durationMs)
{
	if (m_recording.isEmpty())
		return;
	m_programme.push_back(QJsonObject{{"ms", double(m_broadcaster->recordMs())},
					  {"plan", "Ralenti"},
					  {"type", "ralenti"},
					  {"angle", angle},
					  {"source", double(fromMs)},
					  {"vitesse", speedPercent},
					  {"transition", "fade_transition"},
					  {"duree", durationMs}});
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
