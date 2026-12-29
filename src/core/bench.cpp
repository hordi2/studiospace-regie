#include "bench.h"
#include "engine.h"
#include "studio.h"
#include "ui/sourcedisplay.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>
#include <QThread>
#include <cstdio>

int runBench(Engine &engine, Studio &studio, int seconds, const QString &reportPath)
{
	const EngineSettings &cfg = engine.settings();
	// Warm-up: the first frames include shader compilation and source creation.
	QElapsedTimer warm;
	warm.start();
	while (warm.elapsed() < 2000) {
		QCoreApplication::processEvents();
		QThread::msleep(20);
	}
	const EngineStats start = engine.stats();
	QJsonArray samples;
	double worstMs = 0, sumMs = 0;
	for (int i = 0; i < seconds; ++i) {
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 1000) {
			QCoreApplication::processEvents();
			QThread::msleep(20);
		}
		const EngineStats s = engine.stats();
		worstMs = std::max(worstMs, s.frameTimeMs);
		sumMs += s.frameTimeMs;
		samples.append(QJsonObject{{"t", i + 1}, {"fps", s.activeFps}, {"frame_ms", s.frameTimeMs}});
		std::printf("[%3d s] %.1f i/s, %.2f ms/image\n", i + 1, s.activeFps, s.frameTimeMs);
		std::fflush(stdout);
	}
	const EngineStats end = engine.stats();
	const uint32_t rendered = end.renderedFrames - start.renderedFrames;
	const uint32_t lagged = end.laggedFrames - start.laggedFrames;
	const double lagPct = rendered ? 100.0 * lagged / rendered : 100.0;
	// Success criterion of P1: fewer than 0.1 % late frames over the run.
	const bool ok = rendered > 0 && lagPct < 0.1;

	QJsonObject report{
		{"prototype", "P1 moteur"},
		{"machine", QSysInfo::prettyProductName() + " · " + QSysInfo::currentCpuArchitecture()},
		{"graphics", engine.graphicsName()},
		{"width", int(cfg.width)}, {"height", int(cfg.height)}, {"fps", int(cfg.fps)},
		{"sources", int(studio.shots().size())},
		{"seconds", seconds},
		{"rendered_frames", int(rendered)},
		{"lagged_frames", int(lagged)},
		{"lagged_percent", lagPct},
		{"avg_frame_ms", seconds ? sumMs / seconds : 0},
		{"worst_frame_ms", worstMs},
		{"budget_ms", 1000.0 / cfg.fps},
		{"success", ok},
		{"samples", samples}};
	QFile f(reportPath);
	if (f.open(QIODevice::WriteOnly))
		f.write(QJsonDocument(report).toJson());
	std::printf("%s : %u images, %u en retard (%.3f %%) -> rapport %s\n", ok ? "RÉUSSI" : "ÉCHEC",
		    rendered, lagged, lagPct, reportPath.toUtf8().constData());
	return ok ? 0 : 1;
}

// --ecrans-test: the régie window (and the multiview) open, n seconds. Says
// how long the engine takes per frame, how many frames came late, and how long
// the interface thread was stuck at worst (a stuck interface = jerky previews).
int runScreensBench(Engine &engine, int seconds, const QString &reportPath)
{
	QElapsedTimer warm;
	warm.start();
	while (warm.elapsed() < 3000)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
	const EngineStats start = engine.stats();
	uint64_t asked0, drawn0;
	displaydraw::counters(asked0, drawn0);
	QElapsedTimer clock;
	clock.start();
	qint64 last = 0, worstGap = 0, gaps40 = 0, ticks = 0;
	double sumMs = 0, worstMs = 0;
	int samples = 0;
	qint64 nextSample = 1000;
	while (clock.elapsed() < qint64(seconds) * 1000) {
		QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
		const qint64 now = clock.elapsed();
		const qint64 gap = now - last;
		last = now;
		++ticks;
		worstGap = std::max(worstGap, gap);
		if (gap > 40)
			++gaps40;
		if (now >= nextSample) {
			nextSample += 1000;
			const EngineStats s = engine.stats();
			sumMs += s.frameTimeMs;
			worstMs = std::max(worstMs, s.frameTimeMs);
			++samples;
		}
		QThread::usleep(2000);
	}
	const EngineStats end = engine.stats();
	uint64_t asked1, drawn1;
	displaydraw::counters(asked1, drawn1);
	const uint32_t rendered = end.renderedFrames - start.renderedFrames;
	const uint32_t lagged = end.laggedFrames - start.laggedFrames;
	const double lagPct = rendered ? 100.0 * lagged / rendered : 100.0;
	QJsonObject report{{"seconds", seconds},
			   {"screens", SourceDisplay::totalCount()},
			   {"screens_drawing", SourceDisplay::activeCount()},
			   {"pictures_per_frame", rendered ? double(asked1 - asked0) / rendered : 0},
			   {"source_draws_per_frame", rendered ? double(drawn1 - drawn0) / rendered : 0},
			   {"rendered_frames", int(rendered)},
			   {"lagged_frames", int(lagged)},
			   {"lagged_percent", lagPct},
			   {"avg_frame_ms", samples ? sumMs / samples : 0},
			   {"worst_frame_ms", worstMs},
			   {"ui_worst_stall_ms", int(worstGap)},
			   {"ui_stalls_over_40ms", int(gaps40)}};
	std::printf("ECRANS %s\n", QJsonDocument(report).toJson(QJsonDocument::Compact).constData());
	std::fflush(stdout);
	if (!reportPath.isEmpty()) {
		QFile f(reportPath);
		if (f.open(QIODevice::WriteOnly))
			f.write(QJsonDocument(report).toJson());
	}
	return 0;
}
