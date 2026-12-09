#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;

// Live speech to text from the program sound (whisper.cpp, on this computer:
// nothing leaves the machine). Lines become subtitles on air and an .srt file
// next to the recording.
class Transcriber : public QObject {
	Q_OBJECT
public:
	struct Model {
		QString id, label, file;
		int sizeMb;
	};
	static QVector<Model> models();

	explicit Transcriber(QObject *parent = nullptr);
	~Transcriber() override;

	static bool builtIn(); // false when this build has no speech engine
	QString modelId() const { return m_model; }
	void setModelId(const QString &id) { m_model = id; }
	QString modelPath() const;
	void setModelFile(const QString &path) { m_modelFile = path; } // tests
	bool modelReady() const;
	void downloadModel();
	bool downloading() const { return m_reply != nullptr; }

	QString language() const { return m_lang; } // "fr", "en", "es", "auto"
	void setLanguage(const QString &l) { m_lang = l; }
	bool translate() const { return m_translate; } // into English
	void setTranslate(bool on) { m_translate = on; }
	// Languages the recognition understands (id, name).
	static QVector<QPair<QString, QString>> languages();
	// Names and words to spell right ("StudioSpace, Pasteur Mukendi, Gombe"):
	// they guide the recognition and fix the spelling of what is heard.
	QString vocabulary() const { return m_vocab; }
	void setVocabulary(const QString &v) { m_vocab = v; }
	QString fixSpelling(const QString &text) const;
	// The lines also go into the live picture as captions (CC) for the platforms.
	bool captions() const { return m_captions; }
	void setCaptions(bool on) { m_captions = on; }

	bool start(QString *error = nullptr);
	void stop();
	bool running() const { return m_running; }

	// Writes every final line to this .srt (times from now); empty = no file.
	void setSrtFile(const QString &path);
	const QStringList &lines() const { return m_lines; }

	// Words of a 16 kHz mono piece with their times (ms from its start), for
	// the editor (editing by the text, animated subtitles). Uses its own copy
	// of the model, so the live recognition can go on at the same time.
	struct TimedWord {
		qint64 a = 0, b = 0;
		QString text;
	};
	QVector<TimedWord> recogniseWords(const float *pcm, size_t n);

	// Tests: transcribe a 16 kHz mono float file at once.
	QString transcribeFile(const QString &wavPath);

	bool save(const QString &path) const;
	bool load(const QString &path);

signals:
	void partial(const QString &text); // the sentence being spoken
	void line(const QString &text);    // a finished sentence
	void downloadProgress(int percent);
	void modelChanged();
	void stateChanged();

private:
	static void onAudio(void *param, size_t mix, struct audio_data *data);
	void worker();
	QString run(const float *pcm, size_t n);
	void emitLine(const QString &text);

	QString m_model = "base";
	QString m_modelFile;
	QString m_lang = "fr";
	bool m_translate = false;
	QString m_vocab;
	bool m_captions = true;
	void *m_ctx = nullptr; // whisper_context
	void *m_wordCtx = nullptr; // the editor's copy
	std::mutex m_wordLock;
	std::thread m_thread;
	std::atomic<bool> m_running{false};
	std::mutex m_lock;
	std::vector<float> m_pcm; // 16 kHz mono since the start of the sentence
	QStringList m_lines;
	QString m_srt;
	qint64 m_srtStartMs = 0;
	qint64 m_lineStartMs = 0;
	int m_srtIndex = 0;
	QNetworkAccessManager *m_net = nullptr;
	QNetworkReply *m_reply = nullptr;
	QFile *m_download = nullptr;
};
