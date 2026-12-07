#include "transcriber.h"
#include "appsettings.h"
#include "ui/i18n.h"
#include <obs.h>
#include <util/platform.h>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTextStream>
#include <cmath>
#ifdef STUDIOSPACE_WHISPER
#include <whisper.h>
#endif

static constexpr int kRate = 16000;

QVector<Transcriber::Model> Transcriber::models()
{
	return {{"base", T("Rapide (conseillé)"), "ggml-base-q5_1.bin", 57},
		{"small", T("Précis (ordinateur puissant)"), "ggml-small-q5_1.bin", 181},
		{"tiny", T("Très léger (petit ordinateur)"), "ggml-tiny-q5_1.bin", 31}};
}

QVector<QPair<QString, QString>> Transcriber::languages()
{
	return {{"fr", T("Français")},  {"en", T("Anglais")},   {"ln", T("Lingala")},
		{"sw", T("Swahili")},   {"pt", T("Portugais")}, {"es", T("Espagnol")},
		{"ar", T("Arabe")},     {"de", T("Allemand")},  {"auto", T("Détecter tout seul")}};
}

QString Transcriber::fixSpelling(const QString &text) const
{
	// Each word of the vocabulary keeps its spelling, whatever the case heard.
	QString out = text;
	for (QString w : m_vocab.split(QRegularExpression("[,;\\n]"), Qt::SkipEmptyParts)) {
		w = w.trimmed();
		if (w.size() < 2)
			continue;
		QString loose = QRegularExpression::escape(w);
		loose.replace("\\ ", "[\\s-]?"); // "Studio Space" → StudioSpace
		const QRegularExpression re("\\b" + loose + "\\b", QRegularExpression::CaseInsensitiveOption |
										QRegularExpression::UseUnicodePropertiesOption);
		out.replace(re, w);
	}
	return out;
}

Transcriber::Transcriber(QObject *parent) : QObject(parent) {}

Transcriber::~Transcriber()
{
	stop();
#ifdef STUDIOSPACE_WHISPER
	if (m_ctx)
		whisper_free(static_cast<whisper_context *>(m_ctx));
	if (m_wordCtx)
		whisper_free(static_cast<whisper_context *>(m_wordCtx));
#endif
}

bool Transcriber::builtIn()
{
#ifdef STUDIOSPACE_WHISPER
	return true;
#else
	return false;
#endif
}

QString Transcriber::modelPath() const
{
	if (!m_modelFile.isEmpty())
		return m_modelFile;
	for (const Model &m : models())
		if (m.id == m_model)
			return appsettings::folder() + "/modeles/" + m.file;
	return {};
}

bool Transcriber::modelReady() const
{
	const QFileInfo f(modelPath());
	return f.exists() && f.size() > 1000000;
}

void Transcriber::downloadModel()
{
	if (m_reply)
		return;
	QString file;
	for (const Model &m : models())
		if (m.id == m_model)
			file = m.file;
	if (file.isEmpty())
		return;
	if (!m_net)
		m_net = new QNetworkAccessManager(this);
	QDir().mkpath(QFileInfo(modelPath()).absolutePath());
	m_download = new QFile(modelPath() + ".part", this);
	if (!m_download->open(QIODevice::WriteOnly)) {
		delete m_download;
		m_download = nullptr;
		return;
	}
	QNetworkRequest req(QUrl("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + file));
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	m_reply = m_net->get(req);
	connect(m_reply, &QNetworkReply::readyRead, this, [this] { m_download->write(m_reply->readAll()); });
	connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
		if (total > 0)
			emit downloadProgress(int(got * 100 / total));
	});
	connect(m_reply, &QNetworkReply::finished, this, [this] {
		m_download->write(m_reply->readAll());
		m_download->close();
		const bool ok = m_reply->error() == QNetworkReply::NoError && m_download->size() > 1000000;
		if (ok) {
			QFile::remove(modelPath());
			m_download->rename(modelPath());
		} else {
			m_download->remove();
		}
		m_download->deleteLater();
		m_download = nullptr;
		m_reply->deleteLater();
		m_reply = nullptr;
		emit downloadProgress(ok ? 100 : -1);
		emit modelChanged();
	});
	emit stateChanged();
}

bool Transcriber::start(QString *error)
{
	if (m_running)
		return true;
#ifdef STUDIOSPACE_WHISPER
	if (!modelReady()) {
		if (error)
			*error = T("Téléchargez d'abord le modèle de reconnaissance.");
		return false;
	}
	if (m_ctx) {
		whisper_free(static_cast<whisper_context *>(m_ctx));
		m_ctx = nullptr;
	}
	whisper_context_params cp = whisper_context_default_params();
	cp.use_gpu = true;
	m_ctx = whisper_init_from_file_with_params(modelPath().toUtf8().constData(), cp);
	if (!m_ctx) {
		if (error)
			*error = T("Le modèle de reconnaissance n'a pas pu être chargé.");
		return false;
	}
	{
		std::lock_guard<std::mutex> g(m_lock);
		m_pcm.clear();
	}
	m_lineStartMs = QDateTime::currentMSecsSinceEpoch();
	audio_convert_info conv = {};
	conv.samples_per_sec = kRate;
	conv.format = AUDIO_FORMAT_FLOAT;
	conv.speakers = SPEAKERS_MONO;
	obs_add_raw_audio_callback(0, &conv, &Transcriber::onAudio, this);
	m_running = true;
	m_thread = std::thread([this] { worker(); });
	emit stateChanged();
	return true;
#else
	if (error)
		*error = T("Cette version n'a pas la reconnaissance vocale.");
	return false;
#endif
}

void Transcriber::stop()
{
	if (!m_running)
		return;
	obs_remove_raw_audio_callback(0, &Transcriber::onAudio, this);
	m_running = false;
	if (m_thread.joinable())
		m_thread.join();
	emit partial(QString());
	emit stateChanged();
}

void Transcriber::onAudio(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<Transcriber *>(param);
	const auto *s = reinterpret_cast<const float *>(data->data[0]);
	if (!s)
		return;
	std::lock_guard<std::mutex> g(self->m_lock);
	self->m_pcm.insert(self->m_pcm.end(), s, s + data->frames);
}

static float rms(const float *p, size_t n)
{
	double sum = 0;
	for (size_t i = 0; i < n; ++i)
		sum += double(p[i]) * p[i];
	return n ? float(std::sqrt(sum / double(n))) : 0.0f;
}

void Transcriber::worker()
{
	// Every second: transcribe the sentence so far (partial). A pause of half a
	// second, or 8 seconds of speech, ends the sentence (line).
	uint64_t next = os_gettime_ns();
	while (m_running) {
		next += 1000000000ull;
		os_sleepto_ns(next);
		std::vector<float> pcm;
		{
			std::lock_guard<std::mutex> g(m_lock);
			pcm = m_pcm;
		}
		if (pcm.size() < size_t(kRate)) // under a second: wait
			continue;
		const size_t tail = size_t(kRate) / 2;
		const bool pause = rms(pcm.data() + pcm.size() - tail, tail) < 0.008f;
		const bool longEnough = pcm.size() >= size_t(kRate) * 8;
		if (rms(pcm.data(), pcm.size()) < 0.006f) {
			// Silence only: forget it.
			std::lock_guard<std::mutex> g(m_lock);
			m_pcm.erase(m_pcm.begin(), m_pcm.begin() + std::min(m_pcm.size(), pcm.size()));
			m_lineStartMs = QDateTime::currentMSecsSinceEpoch();
			continue;
		}
		const QString text = run(pcm.data(), pcm.size());
		if (pause || longEnough) {
			{
				std::lock_guard<std::mutex> g(m_lock);
				// Keep a fifth of a second to not cut the next word.
				const size_t keep = size_t(kRate) / 5;
				const size_t drop = pcm.size() > keep ? pcm.size() - keep : 0;
				m_pcm.erase(m_pcm.begin(), m_pcm.begin() + std::min(m_pcm.size(), drop));
			}
			QMetaObject::invokeMethod(this, [this, text] { emitLine(text); }, Qt::QueuedConnection);
		} else {
			QMetaObject::invokeMethod(this, [this, text] { emit partial(text); }, Qt::QueuedConnection);
		}
	}
}

QString Transcriber::run(const float *pcm, size_t n)
{
#ifdef STUDIOSPACE_WHISPER
	auto *ctx = static_cast<whisper_context *>(m_ctx);
	if (!ctx)
		return {};
	whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
	const QByteArray lang = m_lang.toUtf8();
	p.language = lang.constData();
	p.translate = m_translate;
	p.no_context = true;
	const QByteArray prompt = m_vocab.simplified().toUtf8();
	if (!prompt.isEmpty())
		p.initial_prompt = prompt.constData();
	p.single_segment = false;
	p.print_progress = false;
	p.print_realtime = false;
	p.print_timestamps = false;
	p.print_special = false;
	p.suppress_blank = true;
	p.n_threads = std::max(2, std::min(8, int(std::thread::hardware_concurrency()) - 2));
	if (whisper_full(ctx, p, pcm, int(n)) != 0)
		return {};
	QString text;
	for (int i = 0; i < whisper_full_n_segments(ctx); ++i)
		text += QString::fromUtf8(whisper_full_get_segment_text(ctx, i));
	// Sound labels ("[Musique]", "(applaudissements)") are not words.
	static const QRegularExpression labels(R"(\[[^\]]*\]|\([^)]*\)|\*[^*]*\*)");
	text.remove(labels);
	return fixSpelling(text.simplified());
#else
	Q_UNUSED(pcm);
	Q_UNUSED(n);
	return {};
#endif
}

static QString srtTime(qint64 ms)
{
	ms = std::max<qint64>(0, ms);
	return QString("%1:%2:%3,%4")
		.arg(ms / 3600000, 2, 10, QChar('0'))
		.arg(ms / 60000 % 60, 2, 10, QChar('0'))
		.arg(ms / 1000 % 60, 2, 10, QChar('0'))
		.arg(ms % 1000, 3, 10, QChar('0'));
}

void Transcriber::emitLine(const QString &text)
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (!text.isEmpty()) {
		m_lines << text;
		if (m_lines.size() > 200)
			m_lines.removeFirst();
		if (!m_srt.isEmpty()) {
			QFile f(m_srt);
			if (f.open(QIODevice::Append | QIODevice::Text)) {
				QTextStream out(&f);
				out << ++m_srtIndex << "\n"
				    << srtTime(m_lineStartMs - m_srtStartMs) << " --> " << srtTime(now - m_srtStartMs) << "\n"
				    << text << "\n\n";
			}
		}
		emit line(text);
	}
	emit partial(QString());
	m_lineStartMs = now;
}

void Transcriber::setSrtFile(const QString &path)
{
	m_srt = path;
	m_srtStartMs = QDateTime::currentMSecsSinceEpoch();
	m_srtIndex = 0;
}

QVector<Transcriber::TimedWord> Transcriber::recogniseWords(const float *pcm, size_t n)
{
	QVector<TimedWord> out;
#ifdef STUDIOSPACE_WHISPER
	std::lock_guard<std::mutex> g(m_wordLock);
	if (!modelReady() || n < 1600)
		return out;
	if (!m_wordCtx) {
		whisper_context_params cp = whisper_context_default_params();
		m_wordCtx = whisper_init_from_file_with_params(modelPath().toUtf8().constData(), cp);
		if (!m_wordCtx)
			return out;
	}
	auto *ctx = static_cast<whisper_context *>(m_wordCtx);
	whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
	const QByteArray lang = m_lang.toUtf8();
	p.language = lang.constData();
	p.translate = m_translate;
	p.no_context = true;
	const QByteArray prompt = m_vocab.simplified().toUtf8();
	if (!prompt.isEmpty())
		p.initial_prompt = prompt.constData();
	// One word per segment, with its own times.
	p.token_timestamps = true;
	p.max_len = 1;
	p.split_on_word = true;
	p.print_progress = false;
	p.print_realtime = false;
	p.print_timestamps = false;
	p.print_special = false;
	p.suppress_blank = true;
	p.n_threads = std::max(2, std::min(8, int(std::thread::hardware_concurrency()) - 1));
	if (whisper_full(ctx, p, pcm, int(n)) != 0)
		return out;
	static const QRegularExpression labels(R"(^\[.*\]$|^\(.*\)$|^\*.*\*$)");
	for (int i = 0; i < whisper_full_n_segments(ctx); ++i) {
		const QString w = fixSpelling(QString::fromUtf8(whisper_full_get_segment_text(ctx, i)).trimmed());
		if (w.isEmpty() || labels.match(w).hasMatch())
			continue;
		// Times in hundredths of a second.
		out.push_back({whisper_full_get_segment_t0(ctx, i) * 10, whisper_full_get_segment_t1(ctx, i) * 10, w});
	}
#else
	Q_UNUSED(pcm);
	Q_UNUSED(n);
#endif
	return out;
}

QString Transcriber::transcribeFile(const QString &wavPath)
{
#ifdef STUDIOSPACE_WHISPER
	QFile f(wavPath);
	if (!f.open(QIODevice::ReadOnly) || !modelReady())
		return {};
	const QByteArray raw = f.readAll();
	if (!m_ctx) {
		whisper_context_params cp = whisper_context_default_params();
		m_ctx = whisper_init_from_file_with_params(modelPath().toUtf8().constData(), cp);
	}
	return run(reinterpret_cast<const float *>(raw.constData()), size_t(raw.size()) / sizeof(float));
#else
	Q_UNUSED(wavPath);
	return {};
#endif
}

bool Transcriber::save(const QString &path) const
{
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(QJsonObject{{"modele", m_model},
					      {"langue", m_lang},
					      {"traduire", m_translate},
					      {"vocabulaire", m_vocab},
					      {"plateformes", m_captions}}).toJson());
	return true;
}

bool Transcriber::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
	m_model = o["modele"].toString("base");
	m_lang = o["langue"].toString("fr");
	m_translate = o["traduire"].toBool(false);
	m_vocab = o["vocabulaire"].toString();
	m_captions = o["plateformes"].toBool(true);
	return true;
}
