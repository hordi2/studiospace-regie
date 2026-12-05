#include "bench.h"
#include "engine.h"
#include "mainwindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QMessageBox>

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QApplication::setApplicationName("StudioSpace");
	QApplication::setApplicationVersion("0.1.0");

	QCommandLineParser cli;
	cli.setApplicationDescription("StudioSpace · régie live et podcast");
	cli.addHelpOption();
	cli.addVersionOption();
	QCommandLineOption res("resolution", "Format du programme, ex. 1920x1080 ou 3840x2160.", "LxH", "1920x1080");
	QCommandLineOption fps("fps", "Images par seconde.", "n", "60");
	QCommandLineOption sources("sources", "Nombre de caméras simulées.", "n", "4");
	QCommandLineOption media("media", "Fichier vidéo lu en boucle par chaque caméra simulée.", "fichier");
	QCommandLineOption bench("bench", "Mesure sans fenêtre pendant n secondes, puis quitte.", "n");
	QCommandLineOption report("report", "Chemin du rapport JSON de mesure.", "fichier", "rapport_p1.json");
	QCommandLineOption snap("snapshot", "Enregistre une image du programme (PNG) et quitte.", "fichier");
	cli.addOptions({res, fps, sources, media, bench, report, snap});
	cli.process(app);

	EngineSettings s;
	const QStringList wh = cli.value(res).split('x');
	if (wh.size() == 2) {
		s.width = wh[0].toUInt();
		s.height = wh[1].toUInt();
	}
	s.fps = cli.value(fps).toUInt();
	s.sources = cli.value(sources).toInt();
	s.media = cli.value(media);

	Engine engine;
	QString error;
	if (!engine.start(s, &error)) {
		if (cli.isSet(bench)) {
			fprintf(stderr, "%s\n", error.toUtf8().constData());
			return 2;
		}
		QMessageBox::critical(nullptr, "StudioSpace", error);
		return 2;
	}

	if (cli.isSet(snap)) {
		// Let a few frames render so every source is on screen.
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 1500)
			QCoreApplication::processEvents();
		return engine.snapshot(cli.value(snap)) ? 0 : 1;
	}

	if (cli.isSet(bench))
		return runBench(engine, cli.value(bench).toInt(), cli.value(report));

	MainWindow w(&engine);
	w.show();
	return app.exec();
}
