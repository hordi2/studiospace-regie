#pragma once
#include <obs.h>
#include <QObject>
#include <QString>
#include <QPair>
#include <QVector>
#include <atomic>
#include <functional>

// The editing studio ("studio de montage"): open a recording, play it, keep
// or cut passages, grade the colour (sliders, LUT looks), add a mask, export.
//
// The picture is graded live with libobs filters on the media source, so what
// the editor shows is what the export renders. Two exports:
//  - "rapide": cuts only, the file's own streams are copied (no quality loss,
//    seconds instead of minutes; cuts land on the nearest key frame);
//  - "rendu": colour and mask included, rendered in real time through a
//    private video mix (takes the duration of the kept passages).
class Montage : public QObject {
	Q_OBJECT
public:
	struct Range {
		qint64 a = 0, b = 0; // ms
	};
	struct Marker {
		QString kind; // "moment" or "couper"
		qint64 ms = 0;
		QString shot;
	};
	struct SubLine {
		qint64 a = 0, b = 0;
		QString text;
	};
	struct Grade {
		double light = 0, contrast = 0, saturation = 0, gamma = 0, hue = 0, temperature = 0; // -1..1 (hue: degrees)
		QString lut;    // .cube or .png file, empty = none
		double lutAmount = 1.0;
		QString mask;   // "", "vignette", "cercle", "cinema"
		double maskSoftness = 0.5;
		bool isNeutral() const;
	};

	explicit Montage(QObject *parent = nullptr);
	~Montage() override;

	bool open(const QString &file);
	void close();
	QString file() const { return m_file; }
	bool isOpen() const { return m_media != nullptr; }
	obs_source_t *media() const { return m_media; }
	// The graded picture (the file inside its private scene, programme size).
	obs_source_t *picture() const { return m_scene ? obs_scene_get_source(m_scene) : nullptr; }

	// Playback.
	qint64 durationMs() const;
	qint64 positionMs() const;
	bool playing() const;
	void play();
	void pause();
	void seek(qint64 ms);

	// Passages.
	qint64 inMs() const { return m_in; }
	qint64 outMs() const { return m_out < 0 ? durationMs() : m_out; }
	void setIn(qint64 ms);
	void setOut(qint64 ms);
	const QVector<Range> &cuts() const { return m_cuts; }
	void addCut(qint64 a, qint64 b);
	void removeCut(int i);
	int importCutMarkers(); // pairs of ✂ from the régie become cuts
	QVector<Range> kept() const;
	qint64 keptMs() const;
	const QVector<Marker> &markers() const { return m_markers; }
	const QVector<SubLine> &subtitles() const { return m_subs; }

	// Colour and mask.
	const Grade &grade() const { return m_grade; }
	void setGrade(const Grade &g);
	static QStringList builtInLooks();        // names
	static QString lookFile(const QString &); // .cube written on first use

	// Export.
	bool exporting() const { return m_exporting; }
	bool exportFast(const QString &path, QString *error);
	bool exportRender(const QString &path, QString *error);
	void cancelExport();
	static QStringList recentFiles(const QString &folder);

signals:
	void changed();     // passages, grade
	void opened();
	void exportProgress(double fraction);
	void exportFinished(bool ok, const QString &pathOrError);

private:
	void applyGrade();
	void writeMask();
	void loadSidecars();
	void save() const;
	void stopRender(bool ok, const QString &msg);
	static void onRenderStop(void *data, calldata_t *cd);

	QString m_file;
	obs_source_t *m_media = nullptr;
	obs_scene_t *m_scene = nullptr;
	obs_view_t *m_view = nullptr;
	video_t *m_video = nullptr;
	obs_source_t *m_color = nullptr, *m_lut = nullptr, *m_mask = nullptr;
	qint64 m_in = 0, m_out = -1;
	QVector<Range> m_cuts;
	QVector<Marker> m_markers;
	QVector<SubLine> m_subs;
	Grade m_grade;

	std::atomic<bool> m_exporting{false};
	std::atomic<bool> m_cancel{false};
	obs_output_t *m_output = nullptr;
	obs_encoder_t *m_venc = nullptr, *m_aenc = nullptr;
	class QTimer *m_renderTimer = nullptr;
	class QThread *m_fast = nullptr; // fast export running
	QVector<Range> m_renderSegs;
	int m_renderSeg = 0;
	qint64 m_renderDone = 0;
	QString m_renderPath;
	QVector<QPair<obs_weak_source_t *, uint32_t>> m_borrowed; // sources whose mix 5 the export uses
};
