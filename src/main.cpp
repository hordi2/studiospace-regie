#include "core/habillagestyles.h"
#include "core/bench.h"
#include "core/engine.h"
#include "core/studio.h"
#include "core/isorecorder.h"
#include "core/replay.h"
#include "core/edit/editbridge.h"
namespace edit { int runEditTests(); }
#include "core/edit/editrender.h"
#include "core/audiomixer.h"
#include "core/broadcaster.h"
#include "core/nettest.h"
#include "core/camfinder.h"
#include "core/habillage.h"
#include "ui/catalogue.h"
#include "core/cinelut.h"
#include "core/edit/editdemo.h"
#include "ui/studiomontage.h"
#include <QDir>
#include "core/sdiout.h"
#include "core/remote.h"
#include "core/camcontrol.h"
#include "core/remotelink.h"
#include "core/undo.h"
#include "core/scripts.h"
#include "core/appsettings.h"
#include "core/virtualcam.h"
#include "core/modes.h"
#include "core/vertical.h"
#include "core/moments.h"
#include "core/deskinput.h"
#include "core/ptz.h"
#include "core/transcriber.h"
#include "core/autodirector.h"
#include "core/guests.h"
#include "core/sourcecatalog.h"
#include "ui/regiewindow.h"
#include "ui/habillagedialog.h"
#include "ui/sceneeditor.h"
#include "ui/scenecanvas.h"
#include "ui/sourcesdialog.h"
#include "ui/transitionsdialog.h"
#include "ui/elementdialog.h"
#include "ui/filtersdialog.h"
#include "ui/audioconsole.h"
#include "ui/habillagedialog.h"
#include "core/elementsource.h"
#include <QPainter>
#include "core/framesource.h"
#include "ui/welcome.h"
#include "ui/theme.h"
#include "ui/i18n.h"
#include "ui/sourcetunedialog.h"
#include "core/platform.h"
#include "core/gradefilter.h"
#include <QPainter>
#include <QThread>
#include "ui/camerascolordialog.h"
#include "core/livegrade.h"
#include "core/clapsync.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QTimer>
#include <QScreen>
#include <QFileInfo>
#include <QStandardPaths>
#include "core/camformat.h"
#include "core/phonecam.h"

// --elements-captures: the new elements, scene in a scene, filters, sound and fonts.
static void pumpMs(int ms)
{
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

static int runElementsCaptures(Studio *studio, AudioMixer *mixer, Habillage *hab, Engine *engine, Broadcaster *b,
			       QWidget *parent, const QString &dir, const QStringList &files)
{
	QDir().mkpath(dir);
	const QString photo = files.value(0), music = files.value(1);
	auto make = [studio](const char *id, const QString &name, obs_data_t *d) {
		obs_source_t *s = obs_source_create(id, name.toUtf8().constData(), d, nullptr);
		obs_data_release(d);
		return s;
	};
	auto element = [studio](const QString &kind, std::function<void(obs_data_t *)> tune) {
		obs_data_t *d = element::defaults(kind);
		if (tune)
			tune(d);
		obs_source_t *s = obs_source_create("studiospace_element", element::label(kind).toUtf8().constData(), d, nullptr);
		obs_data_release(d);
		return s;
	};
	obs_data_t *pd = obs_data_create();
	obs_data_set_string(pd, "file", photo.toUtf8().constData());
	obs_source_t *bg = make("image_source", "Salle de culte", pd);
	// Music with sound: the visualiser listens to it, the console shows its strip.
	obs_data_t *md = obs_data_create();
	obs_data_set_bool(md, "is_local_file", true);
	obs_data_set_string(md, "local_file", music.toUtf8().constData());
	obs_data_set_bool(md, "looping", true);
	obs_data_set_bool(md, "hw_decode", false);
	obs_source_t *song = make("ffmpeg_source", "Louange d'attente", md);
	studio->addShot("Louange d'attente", "Média", QString(), song);

	// A shared band (logo + ticker) used by two scenes.
	const int band = studio->addScene("Bandeau commun");
	obs_source_t *ticker = element("defilant", [](obs_data_t *d) {
		obs_data_set_string(d, "text", "Bienvenue au culte du dimanche  ·  Offrandes : scannez le QR code  ·  Retrouvez-nous chaque mercredi à 18 h");
		obs_data_set_string(d, "label", "INFO");
	});
	studio->addToScene(band, ticker);
	const int sc = studio->addScene("Culte · attente");
	studio->addToScene(sc, bg);
	obs_source_t *countdown = element("rebours", [](obs_data_t *d) {
		obs_data_set_string(d, "label", "Le culte commence dans");
		obs_data_set_string(d, "target", "287");
	});
	obs_source_t *clock = element("horloge", [](obs_data_t *d) {
		obs_data_set_string(d, "label", "Kinshasa");
		obs_data_set_int(d, "w", 420);
		obs_data_set_int(d, "h", 150);
	});
	obs_source_t *qr = element("qr", [](obs_data_t *d) { obs_data_set_string(d, "label", "Faire un don"); });
	obs_source_t *viz = element("visualiseur", [](obs_data_t *d) {
		obs_data_set_string(d, "audio", "Louange d'attente");
		obs_data_set_int(d, "w", 1000);
		obs_data_set_int(d, "h", 200);
	});
	obs_source_t *shape = element("forme", [](obs_data_t *d) {
		obs_data_set_string(d, "shape", "arrondi");
		obs_data_set_string(d, "color", "#C8070B24");
		obs_data_set_int(d, "w", 900);
		obs_data_set_int(d, "h", 330);
		obs_data_set_int(d, "radius", 60);
		obs_data_set_int(d, "border", 4);
		obs_data_set_string(d, "color2", "#FF1A5BFF");
	});
	auto place = [studio, sc](obs_source_t *src, float x, float y) {
		obs_sceneitem_t *it = studio->addToScene(sc, src);
		vec2 pos = {x, y};
		if (it)
			obs_sceneitem_set_pos(it, &pos);
		return it;
	};
	place(shape, 960, 470);
	place(countdown, 960, 470);
	studio->addToScene(sc, clock);
	studio->addToScene(sc, qr);
	place(viz, 960, 800);
	obs_sceneitem_t *nested = studio->addSceneToScene(sc, band);
	printf("scène dans une scène : %s\n", nested ? "oui" : "NON");
	printf("pas de boucle (le bandeau ne peut pas contenir l'attente) : %s\n",
	       studio->nestableScenes(band).contains(sc) ? "BOUCLE POSSIBLE" : "oui");
	// Scene filter + source filters.
	auto addFilter = [](obs_source_t *src, const char *id, const QString &name, std::function<void(obs_data_t *)> tune) {
		obs_data_t *d = obs_data_create();
		if (tune)
			tune(d);
		obs_source_t *f = obs_source_create_private(id, name.toUtf8().constData(), d);
		obs_data_release(d);
		if (f) {
			obs_source_filter_add(src, f);
			obs_source_release(f);
		}
		return f != nullptr;
	};
	addFilter(studio->shotSource(sc), "color_filter_v2", "Correction des couleurs", [](obs_data_t *d) {
		obs_data_set_double(d, "saturation", 0.25);
		obs_data_set_double(d, "contrast", 0.08);
	});
	addFilter(bg, "color_filter_v2", "Plus chaud", [](obs_data_t *d) { obs_data_set_double(d, "gamma", -0.1); });
	addFilter(bg, "sharpness_filter_v2", "Netteté", nullptr);
	studio->setPreview(sc);

	int code = 0;
	{
		SceneEditor ed(studio, sc, parent);
		ed.resize(1600, 920);
		ed.show();
		pumpMs(2500);
		ed.grab().save(dir + "/1_scene_avec_elements.png");
		for (SceneCanvas *c : ed.findChildren<SceneCanvas *>()) {
			c->select(nullptr);
			pumpMs(1500);
			static_cast<QWidget *>(c)->grab().save(dir + "/2_image_de_la_scene.png");
		}
		ed.hide();
	}
	// The eight elements, each one alone.
	{
		QImage board(1920, 1080, QImage::Format_ARGB32_Premultiplied);
		board.fill(QColor("#070B24"));
		QPainter p(&board);
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		const auto &kinds = element::kinds();
		for (int i = 0; i < kinds.size(); ++i) {
			const QRectF cell(30 + (i % 4) * 470, 40 + (i / 4) * 520, 440, 480);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor("#0D1846"));
			p.drawRoundedRect(cell, 24, 24);
			obs_data_t *d = element::defaults(kinds[i].id);
			if (kinds[i].id == "degrade") {
				obs_data_set_int(d, "w", 800);
				obs_data_set_int(d, "h", 450);
			}
			if (kinds[i].id == "rebours")
				obs_data_set_string(d, "label", "Début dans");
			const QImage img = element::draw(d, 12.4);
			obs_data_release(d);
			const double k = std::min(380.0 / img.width(), 300.0 / img.height());
			const QSizeF sz(img.width() * k, img.height() * k);
			p.drawImage(QRectF(cell.center().x() - sz.width() / 2, cell.top() + 40 + (300 - sz.height()) / 2, sz.width(),
					   sz.height()),
				    img);
			QFont f("Sora");
			f.setPixelSize(26);
			f.setBold(true);
			p.setFont(f);
			p.setPen(Qt::white);
			p.drawText(QRectF(cell.left(), cell.bottom() - 120, cell.width(), 40), Qt::AlignCenter,
				   kinds[i].glyph + "  " + kinds[i].label);
			QFont f2("DM Sans");
			f2.setPixelSize(17);
			p.setFont(f2);
			p.setPen(QColor("#8E9AC8"));
			p.drawText(QRectF(cell.left() + 24, cell.bottom() - 76, cell.width() - 48, 64), Qt::AlignHCenter | Qt::TextWordWrap,
				   kinds[i].hint);
		}
		p.end();
		board.save(dir + "/3_les_8_elements.png");
	}
	// Element windows.
	for (const QString &k : {QString("rebours"), QString("qr"), QString("visualiseur"), QString("forme")}) {
		obs_data_t *d = element::defaults(k);
		if (k == "visualiseur")
			obs_data_set_string(d, "audio", "Louange d'attente");
		ElementDialog dlg(d, true, parent);
		dlg.show();
		pumpMs(600);
		dlg.grab().save(QString("%1/4_fenetre_%2.png").arg(dir, k));
		dlg.hide();
		obs_data_release(d);
	}
	{
		FiltersDialog f(bg, parent);
		f.show();
		pumpMs(600);
		f.grab().save(dir + "/5_filtres_source.png");
	}
	{
		FiltersDialog f(studio->shotSource(sc), parent);
		f.show();
		pumpMs(600);
		f.grab().save(dir + "/6_filtres_scene.png");
	}
	{
		mixer->setPriority(song, false);
		AudioConsole a(mixer, parent);
		a.resize(1400, 860);
		a.show();
		pumpMs(800);
		a.grab().save(dir + "/7_console_son.png");
	}
	{
		Graphic g = Habillage::example(GraphicKind::NameBar);
		g.onAir = false;
		Graphic perso = g;
		perso.perso.police = files.value(2);
		perso.perso.graisse = 1;
		perso.perso.italique = true;
		perso.perso.texte = 130;
		const int i = hab->add(perso);
		HabillageDialog dlg(hab, engine, b, parent);
		dlg.captureEditor(i, dir + "/8_habillage_police.png");
		// Before / after on the picture.
		QImage img(1920, 1080, QImage::Format_ARGB32_Premultiplied);
		img.fill(Qt::black);
		{
			QPainter p(&img);
			p.drawImage(QRect(0, 0, 1920, 1080), QImage(photo));
			QImage top(1920, 1080, QImage::Format_ARGB32_Premultiplied);
			top.fill(Qt::transparent);
			{
				QPainter tp(&top);
				g.onAir = true;
				hab->paintOne(tp, QSize(1920, 1080), g, 1);
			}
			p.drawImage(QRect(0, -300, 1920, 1080), top);
			QImage bot(1920, 1080, QImage::Format_ARGB32_Premultiplied);
			bot.fill(Qt::transparent);
			{
				QPainter bp(&bot);
				perso.onAir = true;
				hab->paintOne(bp, QSize(1920, 1080), perso, 1);
			}
			p.drawImage(QRect(0, 0, 1920, 1080), bot);
		}
		img.save(dir + "/9_nom_avant_apres.png");
	}
	// Saved and read back.
	const QString proj = dir + "/projet_elements.json";
	studio->save(proj);
	QFile pf(proj);
	pf.open(QIODevice::ReadOnly);
	const QByteArray json = pf.readAll();
	printf("projet : éléments %d, scène dans une scène %d, filtres de scène %s\n", int(json.count("studiospace_element")),
	       int(json.count("\\\"scene\\\"")), json.contains("\"filters\"") ? "oui" : "non");
	for (obs_source_t *s : {bg, song, ticker, countdown, clock, qr, viz, shape})
		obs_source_release(s);
	return code;
}

// --scenes-captures: a free scene made of several sources, worked with the mouse.
static int runSceneCaptures(Studio *studio, QWidget *parent, const QString &dir, const QStringList &photos)
{
	QDir().mkpath(dir);
	auto image = [studio](const QString &file, const QString &name) -> obs_source_t * {
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "file", file.toUtf8().constData());
		obs_source_t *s = obs_source_create("image_source", name.toUtf8().constData(), d, nullptr);
		obs_data_release(d);
		studio->addToLibrary(s);
		obs_source_release(s);
		return s;
	};
	QStringList names{"Décor maison", "Fauteuils orange", "Salon violet", "Bibliothèque"};
	QVector<obs_source_t *> srcs;
	for (int i = 0; i < photos.size(); ++i)
		srcs << image(photos[i], i < names.size() ? names[i] : QString("Photo %1").arg(i + 1));
	const QString logoFile = dir + "/logo_tmp.png";
	QImage(":/images/logo_bleu_texteblanc_capsule.png").save(logoFile);
	obs_source_t *logo = image(logoFile, "Logo StudioSpace");
	obs_source_t *text = SceneEditor::createText("Titre de l'émission", "MBOTE SHOW  ·  EN DIRECT DE KINSHASA", 64);
	if (text) {
		studio->addToLibrary(text);
		obs_source_release(text);
	}
	const int sc = studio->addScene("Mbote Show · trois sources");
	const float W = 1920, H = 1080;
	auto place = [studio, sc](obs_source_t *src, float cx, float cy, float w, float h, float rot) {
		obs_sceneitem_t *it = studio->addToScene(sc, src);
		if (!it)
			return it;
		vec2 b = {w, h}, pos = {cx, cy};
		obs_sceneitem_set_bounds(it, &b);
		obs_sceneitem_set_pos(it, &pos);
		obs_sceneitem_set_rot(it, rot);
		return it;
	};
	auto framed = [studio, sc](obs_sceneitem_t *it, int shape, double radius, double border, uint32_t color) {
		if (!it)
			return;
		obs_data_t *s = obs_data_create();
		obs_data_set_int(s, "shape", shape);
		obs_data_set_double(s, "radius", radius);
		obs_data_set_double(s, "border", border);
		obs_data_set_int(s, "border_color", color);
		obs_data_set_double(s, "opacity", 1);
		obs_source_t *f = frame::create(obs_sceneitem_get_source(it), s);
		obs_data_release(s);
		studio->replaceItemSource(sc, it, f);
		obs_source_release(f);
	};
	if (srcs.size() > 0)
		place(srcs[0], W / 2, H / 2, W, H, 0);
	if (srcs.size() > 1)
		framed(place(srcs[1], 1470, 560, 620, 620, 0), 2, 0, 14, 0xFFFF5B1A); // round, blue ring (ABGR)
	if (srcs.size() > 2)
		framed(place(srcs[2], 560, 520, 760, 430, -4), 1, 48, 10, 0xFFFFFFFF); // rounded, white border
	place(logo, 230, 110, 330, 110, 0);
	if (text)
		place(text, 760, 960, 1300, 90, 0);
	studio->setPreview(sc);

	SceneEditor ed(studio, sc, parent);
	int code = ed.captureTour(dir) ? 0 : 1;
	ed.hide();
	{
		TransitionsDialog t(studio, sc, parent);
		if (!t.capture(dir + "/6_transitions.png"))
			code = 1;
	}
	{
		SourcesDialog s(studio, parent);
		s.show();
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 500)
			QCoreApplication::processEvents();
		s.grab().save(dir + "/7_sources.png");
	}
	// Saved and read back: the scene keeps its elements, frames included.
	const QString proj = dir + "/projet_test.json";
	studio->save(proj);
	QFile f(proj);
	f.open(QIODevice::ReadOnly);
	const QByteArray json = f.readAll();
	printf("projet enregistré : %d octets, éléments avec cadre : %d\n", int(json.size()), int(json.count("cadre")));
	QFile::remove(logoFile);
	return code;
}

int main(int argc, char **argv)
{
	platform::beforeApp();
	QApplication app(argc, argv);
	hdraw::loadUserFonts(); // fonts added in the habillage, available everywhere
	QApplication::setApplicationName("StudioSpace");
	QApplication::setApplicationVersion("0.7.0");
	// macOS: iPhones and iPads plugged by cable become cameras (they take a few
	// seconds to appear, so this is switched on at once, not when the list opens).
	platform::allowPhoneScreens();
	theme::loadFonts();

	QCommandLineParser cli;
	cli.setApplicationDescription("StudioSpace · régie live et podcast");
	cli.addHelpOption();
	cli.addVersionOption();
	QCommandLineOption res("resolution", "Format du programme, ex. 1920x1080 ou 3840x2160.", "LxH", "1920x1080");
	QCommandLineOption fps("fps", "Images par seconde.", "n", "60");
	QCommandLineOption sources("sources", "Nombre de plans de test (avec --demo).", "n", "8");
	QCommandLineOption demo("demo", "Démarre avec des plans de test au lieu du projet enregistré.");
	QCommandLineOption media("media", "Fichier vidéo lu en boucle par chaque plan de test.", "fichier");
	QCommandLineOption ecransTest("ecrans-test", "Ouvre la régie n secondes et mesure la fluidité de l'affichage.", "n");
	QCommandLineOption ecransVues("ecrans-vues", "Avec --ecrans-test : multiview, habillage (séparés par des virgules).", "vues");
	QCommandLineOption bench("bench", "Mesure sans fenêtre pendant n secondes, puis quitte.", "n");
	QCommandLineOption report("report", "Chemin du rapport JSON de mesure.", "fichier", "rapport_p1.json");
	QCommandLineOption snap("snapshot", "Enregistre une image du programme (PNG) et quitte.", "fichier");
	QCommandLineOption shot("screenshot", "Enregistre une capture de la fenêtre (PNG) et quitte.", "fichier");
	QCommandLineOption onAir("antenne", "Graphiques d'habillage à afficher au démarrage, ex. nom,logo,direct.",
				 "types");
	QCommandLineOption vsnap("snapshot-vertical", "Enregistre une image du format vertical (PNG) et quitte.", "fichier");
	QCommandLineOption recTest("enregistrement-test", "Enregistre n secondes (16:9 et 9:16) dans le dossier donné par --report, puis quitte.", "n");
	QCommandLineOption habFile("habillage", "Fichier d'habillage à charger (tests).", "fichier");
	QCommandLineOption vertOn("vertical", "Allume l'image verticale 9:16 au démarrage (tests).");
	QCommandLineOption deskTest("console-test", "Branche la console de test : 4 entrées, dont 2 sur des pistes séparées (tests).");
	QCommandLineOption ptzTest("ptz-test", "Envoie des commandes VISCA sur IP à 127.0.0.1:port puis quitte (tests).", "port");
	QCommandLineOption followOpt("suivi", "Avec --realisateur-test : la caméra du plan 2 est une PTZ (VISCA sur 127.0.0.1:port) qui suit les entrées 1 et 2 (tests).", "port");
	QCommandLineOption captionOpt("legende", "Avec --direct-test : envoie ce texte en sous-titres CC toutes les 2 secondes (tests).", "texte");
	QCommandLineOption modeOpt("mode", "Choisit ce mode au démarrage, avec son réalisateur auto et ses sous-titres (studio, eglise, evenement, live, panel).", "id");
	QCommandLineOption dirTest("realisateur-test", "Réalisateur auto sur la console de test pendant n secondes, puis quitte (tests).", "n");
	QCommandLineOption sttTest("transcrire-test", "Transcrit un fichier WAV 16 kHz mono float avec le modèle donné par --modele, puis quitte (tests).", "wav");
	QCommandLineOption sttModel("modele", "Fichier du modèle de reconnaissance (tests).", "fichier");
	QCommandLineOption montageOpt("montage", "Ouvre le studio de montage sur le dossier de ce fichier.", "fichier");
	QCommandLineOption inviteTest("invite-test", "Ajoute l'invité « essai » sur le relais intégré (tests navigateur).");
	QCommandLineOption liveTest("direct-test", "Direct de n secondes vers les serveurs donnés par --serveurs, rapport sur la sortie, puis quitte (tests).", "n");
	QCommandLineOption liveDest("serveurs", "Liste rtmp://hôte/app/clé=hauteurmax séparée par des virgules (tests).", "liste");
	QCommandLineOption srcTest("source-test", "Crée une source « catégorie=valeur » (ex. link=https://…/a.mp4), attend, enregistre son image dans --report puis quitte (tests).", "cat=valeur");
	QCommandLineOption keyTest("fond-vert", "Avec --source-test : retire le fond vert de la source.");
	QCommandLineOption gradeTest("etalonnage", "Avec --source-test : look (chaud, cinema, nb…) et masque ellipse, image du programme.", "look");
	QCommandLineOption remoteTest("telecommande-test", "Ouvre la télécommande (port 8788, code 0000) pendant n secondes puis quitte (tests).", "n");
	QCommandLineOption undoTest("annuler-test", "Supprime, renomme, ajoute puis annule et rétablit ; affiche le résultat (tests).");
	QCommandLineOption scriptTest("script-test", "Lance un script .js pendant n secondes (--report = fichier), affiche son journal (tests).", "n");
	QCommandLineOption hdrOpt("hdr", "Programme HDR : hlg ou pq (tests).", "type");
	QCommandLineOption langOpt("langue", "Langue de l'interface : fr, en ou es.", "code");
	QCommandLineOption cutTest("couper", "Avec --direct-test : coupe la 1re destination au tiers du direct puis la remet aux deux tiers (tests).");
	QCommandLineOption netTest("reseau-test", "Mesure l'envoi (ou prend v Mb/s si v > 0) et affiche la qualité conseillée pour les destinations de --serveurs (tests).", "v");
	QCommandLineOption catOpt("catalogue", "Enregistre les images de tous les modèles d'habillage et des animations dans ce dossier, puis quitte (tests).", "dossier");
	QCommandLineOption catBack("fond", "Avec --catalogue : photo mise derrière les graphiques.", "fichier");
	QCommandLineOption camSearch("recherche-cameras", "Cherche les caméras PTZ (VISCA) et IP (ONVIF) du réseau, affiche la liste et quitte (tests).");
	QCommandLineOption catDesigns("designs", "Avec --catalogue : seulement les designs de verset et leur clip.");
	QCommandLineOption lutOpt("luts", "Écrit les LUT cinéma (.cube) et, avec --fond (photos séparées par des virgules), un aperçu de chaque look, puis quitte (tests).", "dossier");
	QCommandLineOption demoOpt("montage-demo", "Monte un film de démonstration avec les médias de --fond, écrit des images et l'exporte, puis quitte (tests).", "dossier");
	QCommandLineOption demoSize("montage-taille", "Petit côté de l'export de démonstration (720, 1080, 2160).", "pixels", "1080");
	QCommandLineOption demoFormat("montage-format", "Format de l'export de démonstration (16:9, 9:16, 1:1, 4:5).", "format", "16:9");
	QCommandLineOption studioShots("montage-captures", "Ouvre le studio de montage sur le projet --montage-projet, enregistre une image de chaque page dans ce dossier, puis quitte (tests).", "dossier");
	QCommandLineOption studioProject("montage-projet", "Avec --montage-captures : projet .studiomontage à ouvrir.", "fichier");
	QCommandLineOption bridgeOpt("pont-test", "Teste le passage régie → montage (prêt à poster, enregistrement avec repères) avec --fond clip[,enregistrement], puis quitte (tests).", "dossier");
	cli.addOption(bridgeOpt);
	QCommandLineOption k11Opt("incrustation-stabilisation-test", "Teste l'incrustation fond vert et la stabilisation avec --fond tremble,fondvert,photo, écrit des images dans ce dossier et quitte (tests).", "dossier");
	cli.addOption(k11Opt);
	QCommandLineOption aiOpt("ia-test", "Teste les assistants du montage (silences, texte, sous-titres animés, recherche, angle auto, 9:16) avec --fond large.jpg,personne1.jpg,personne2.jpg, écrit dans ce dossier et quitte (tests).", "dossier");
	QCommandLineOption soundOpt("son-test", "Teste le ducking, le débruitage et l'export à -14 LUFS avec --fond voix,musique, écrit dans ce dossier et quitte (tests).", "dossier");
	cli.addOption(soundOpt);
	cli.addOption(aiOpt);
	QCommandLineOption exportOpt("export-test", "Exporte un petit film en H.264, H.265 et ProRes avec chapitres depuis --fond, dans ce dossier, puis quitte (tests).", "dossier");
	cli.addOption(exportOpt);
	QCommandLineOption camColOpt("cameras-couleur-test", "Deux images comme caméras (--fond a,b) : égalise b sur a, pose l'ambiance « culte », écrit les images et la fenêtre dans ce dossier, puis quitte (tests).", "dossier");
	cli.addOption(camColOpt);
	QCommandLineOption clapOpt("clap-test", "Synchro au clap : --fond camera.mp4,micro.wav ; mesure le décalage du micro sur le son de la caméra, l'affiche et quitte (tests).");
	cli.addOption(clapOpt);
	QCommandLineOption fromRecOpt("montage-depuis", "Construit le montage d'un enregistrement de la régie (multicam si les caméras sont là), l'écrit à côté (.studiomontage), affiche ses clips et quitte (tests).", "enregistrement");
	QCommandLineOption unitOpt("montage-unitaire", "Vérifie les opérations de montage (trims, 3 points…) et quitte (tests).");
	QCommandLineOption wizardOpt("assistant", "Montre l'assistant du premier lancement, même s'il a déjà été fait.");
	QCommandLineOption wizardShots("assistant-captures", "Enregistre une image de chaque étape de l'assistant dans ce dossier, puis quitte (tests).", "dossier");
	cli.addOptions({wizardOpt, wizardShots, fromRecOpt, unitOpt});
	QCommandLineOption scenesShots("scenes-captures", "Compose une scène libre avec les photos de --fond (fond,élément,élément), teste la souris (déplacer, agrandir, tourner, calques, annuler), enregistre des images de l'éditeur de scène, des transitions et des sources dans ce dossier, puis quitte (tests).", "dossier");
	cli.addOption(scenesShots);
	QCommandLineOption elementsShots("elements-captures", "Éléments (horloge, compte à rebours…), scène dans une scène, filtres, console son et polices de l'habillage avec --fond photo.jpg,musique.mp3,police : images dans ce dossier, puis quitte (tests).", "dossier");
	cli.addOption(elementsShots);
	cli.addOptions({cutTest, netTest, camSearch, catOpt, catBack, catDesigns, lutOpt, demoOpt, demoSize, demoFormat, studioShots, studioProject});
	cli.addOption(followOpt);
	cli.addOption(captionOpt);
	cli.addOptions({ecransTest, ecransVues});
	cli.addOption(modeOpt);
	cli.addOptions({res, fps, sources, demo, media, bench, report, snap, shot, onAir, habFile, vsnap, recTest, vertOn, deskTest, ptzTest, dirTest, sttTest, sttModel, inviteTest, langOpt, montageOpt, liveTest, liveDest, srcTest, keyTest, gradeTest, remoteTest, undoTest, hdrOpt, scriptTest});
	cli.process(app);
	i18n::setLanguage(cli.isSet(langOpt) ? cli.value(langOpt) : appsettings::get("langue", "fr").toString());

	EngineSettings s;
	const QStringList wh = cli.value(res).split('x');
	if (wh.size() == 2) {
		s.width = wh[0].toUInt();
		s.height = wh[1].toUInt();
	}
	s.fps = cli.value(fps).toUInt();
	// Without options, the format chosen in the settings is used.
	if (!cli.isSet(res)) {
		const QSize f = appsettings::get("video/format", QSize(1920, 1080)).toSize();
		if (f.isValid()) {
			s.width = uint32_t(f.width());
			s.height = uint32_t(f.height());
		}
	}
	if (!cli.isSet(fps))
		s.fps = appsettings::get("video/fps", 60).toUInt();
	s.hdr = cli.isSet(hdrOpt) ? cli.value(hdrOpt) : appsettings::get("video/hdr", "").toString();

	if (cli.isSet(unitOpt))
		return edit::runEditTests();
	if (cli.isSet(fromRecOpt)) {
		QString err;
		const QString rec = cli.value(fromRecOpt);
		edit::Project mp = edit::fromRecording(rec, &err);
		for (const QString &a : mp.angles)
			printf("angle %s  synchro %lld ms\n", qPrintable(mp.angleName(a)), (long long)mp.mediaById(a)->syncMs);
		for (const edit::Clip &c : mp.clips)
			printf("piste %d  %6lld-%6lld  %-22s in %6lld  vitesse %.2f  %s\n", c.track, (long long)c.start,
			       (long long)c.end(), qPrintable(mp.angleName(c.mediaId)), (long long)c.in, c.speed,
			       qPrintable(c.transition));
		const QFileInfo fi(rec);
		return mp.save(fi.absolutePath() + "/" + fi.completeBaseName() + ".studiomontage") ? 0 : 1;
	}
	if (cli.isSet(bridgeOpt))
		return edit::runBridgeTest(cli.value(bridgeOpt), cli.value(catBack).split(',', Qt::SkipEmptyParts));
	if (cli.isSet(exportOpt))
		return edit::runExportTest(cli.value(exportOpt), cli.value(catBack).split(',', Qt::SkipEmptyParts));
	if (cli.isSet(soundOpt))
		return edit::runSoundTest(cli.value(soundOpt), cli.value(catBack).split(',', Qt::SkipEmptyParts));
	if (cli.isSet(aiOpt))
		return edit::runAiTest(cli.value(aiOpt), cli.value(catBack).split(',', Qt::SkipEmptyParts));
	if (cli.isSet(k11Opt))
		return edit::runKeyStabTest(cli.value(k11Opt), cli.value(catBack).split(',', Qt::SkipEmptyParts));
	if (cli.isSet(demoOpt))
		return edit::runDemo(cli.value(demoOpt), cli.value(catBack).split(',', Qt::SkipEmptyParts),
				     cli.value(demoSize).toInt(), cli.value(demoFormat));

	if (cli.isSet(studioShots)) {
		StudioMontage dlg(nullptr, cli.value(studioProject));
		return dlg.captureTour(cli.value(studioShots));
	}

	if (cli.isSet(lutOpt)) {
		// Colour only: no video engine needed.
		const QString dir = cli.value(lutOpt);
		QDir().mkpath(dir + "/cube");
		const QStringList photos = cli.value(catBack).split(',', Qt::SkipEmptyParts);
		for (const cinelut::Look &l : cinelut::looks()) {
			cinelut::writeCube(l.id, QString("%1/cube/StudioSpace_%2.cube").arg(dir, l.id));
			for (int i = 0; i < photos.size(); ++i) {
				QImage src(photos[i]);
				if (src.isNull())
					continue;
				cinelut::apply(src, l.id).save(QString("%1/%2_%3.jpg").arg(dir).arg(i).arg(l.id), "JPG", 92);
			}
			printf("%s\t%s\n", qPrintable(l.id), qPrintable(l.name));
		}
		return 0;
	}

	if (cli.isSet(sttTest)) {
		// Speech engine only: no video engine needed.
		Transcriber t;
		t.setModelFile(cli.value(sttModel));
		t.setLanguage("auto");
		const QString text = t.transcribeFile(cli.value(sttTest));
		printf("transcription : %s\n", qPrintable(text));
		return text.isEmpty() ? 1 : 0;
	}

	Engine engine;
	QString error;
	if (!engine.start(s, &error)) {
		if (cli.isSet(bench) || cli.isSet(snap)) {
			fprintf(stderr, "%s\n", error.toUtf8().constData());
			return 2;
		}
		QMessageBox::critical(nullptr, "StudioSpace", error);
		return 2;
	}

	// Before the project is loaded, so guest shots find their call.
	auto *guestHub = new GuestHub;
	auto *studio = new Studio(s.width, s.height);
	const bool headless = cli.isSet(bench) || cli.isSet(snap) || cli.isSet(vsnap) || cli.isSet(recTest) || cli.isSet(ptzTest) || cli.isSet(dirTest) || cli.isSet(liveTest) || cli.isSet(srcTest) || cli.isSet(remoteTest) || cli.isSet(undoTest) || cli.isSet(scriptTest) || cli.isSet(netTest) || cli.isSet(camSearch) || cli.isSet(camColOpt) || cli.isSet(clapOpt);
	const bool useDemo = cli.isSet(demo) || headless;
	const QString projectPath =
		QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/projet.json";
	if (useDemo)
		studio->addTestShots(cli.value(sources).toInt(), cli.value(media));
	else
		studio->load(projectPath);
	// Cameras saved before the format choice: 1080p when they have it, not
	// the device's own default (often 640×480, or blurry on an iPhone).
	camformat::upgradeOldCameras();
	// An iPhone camera that goes out of range is let go: coming back near the
	// Mac does not take it again until « Connecter l'iPhone » (core/phonecam.h).
	if (!headless)
		phonecam::startWatcher(studio);
	// Screen sources saved before: leave the régie out of the capture too (macOS).
	obs_enum_sources(
		[](void *, obs_source_t *src) {
			if (QByteArray(obs_source_get_unversioned_id(src)) != "screen_capture")
				return true;
			obs_data_t *d = obs_source_get_settings(src);
			if (obs_data_get_int(d, "type") == 0 && !obs_data_has_user_value(d, "hide_obs")) {
				obs_data_t *u = obs_data_create();
				obs_data_set_bool(u, "hide_obs", true);
				obs_source_update(src, u);
				obs_data_release(u);
			}
			obs_data_release(d);
			return true;
		},
		nullptr);
	// Every window of the régie stays out of screen captures (Windows).
	{
		struct CaptureFilter : QObject {
			bool eventFilter(QObject *o, QEvent *e) override
			{
				if (e->type() == QEvent::Show && o->isWidgetType()) {
					auto *w = static_cast<QWidget *>(o);
					if (w->isWindow() && !w->property("ssNoCapture").toBool()) {
						w->setProperty("ssNoCapture", true);
						platform::excludeFromCapture(w);
					}
				}
				return false;
			}
		};
		app.installEventFilter(new CaptureFilter);
	}
	desk::setTestDevice(useDemo);
	auto *mixer = new AudioMixer(studio);
	QObject::connect(guestHub, &GuestHub::audioWanted, mixer,
			 [mixer](const QString &room, const QString &name) { mixer->addGuestAudio(name, room); });
	// Guests and phone cameras see on their screen when they are on air.
	guestHub->setOnAirTest([studio](obs_source_t *src) { return studio->onProgram(src); });
	if (cli.isSet(inviteTest)) {
		// Guest "essai" on the built-in relay, for a browser test.
		guestHub->useLocalRelay();
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "room", "essai");
		obs_source_t *g = obs_source_create(guests::kVideoId, "Invité test", d, nullptr);
		obs_data_release(d);
		studio->addShot("Invité test", T("Invité à distance"), T("Avec invité"), g);
		obs_source_release(g);
		mixer->addGuestAudio("Invité test", "essai");
		// Second guest: each one must hear the other, never himself.
		obs_data_t *d2 = obs_data_create();
		obs_data_set_string(d2, "room", "essai2");
		obs_source_t *g2 = obs_source_create(guests::kVideoId, "Invité test 2", d2, nullptr);
		obs_data_release(d2);
		studio->addShot("Invité test 2", T("Invité à distance"), T("Avec invité"), g2);
		obs_source_release(g2);
		mixer->addGuestAudio("Invité test 2", "essai2");
		// After 25 s the first guest goes on air (tally test).
		QTimer::singleShot(25000, studio, [studio] {
			for (int i = 0; i < studio->shots().size(); ++i)
				if (studio->shots()[i].name == "Invité test") {
					studio->setPreview(i);
					studio->cut();
				}
		});
		obs_data_t *dc = obs_data_create();
		obs_data_set_string(dc, "room", "camera");
		obs_data_set_string(dc, "mode", "camera");
		obs_source_t *c = obs_source_create(guests::kVideoId, "Téléphone test", dc, nullptr);
		obs_data_release(dc);
		studio->addShot("Téléphone test", T("Caméra téléphone"), "", c);
		obs_source_release(c);
		fprintf(stderr, "LIEN CAMÉRA %s\n", guestHub->linkFor("camera", true).toUtf8().constData());
		fprintf(stderr, "LIEN INVITÉ %s\n", guestHub->linkFor("essai").toUtf8().constData());
	}
	auto *broadcaster = new Broadcaster;
	const QString audioPath = QFileInfo(projectPath).absolutePath() + "/audio.json";
	const QString diffusionPath = QFileInfo(projectPath).absolutePath() + "/diffusion.json";
	const QString habillagePath = QFileInfo(projectPath).absolutePath() + "/habillage.json";
	auto *habillage = new Habillage(s.width, s.height);
	if (!useDemo) {
		mixer->load(audioPath);
		broadcaster->load(diffusionPath);
	}
	if (useDemo && cli.isSet(liveDest) && !cli.isSet(liveTest))
		for (const QString &e : cli.value(liveDest).split(',', Qt::SkipEmptyParts)) {
			// Platforms by name for tests: "youtube", "tiktok@9:16", "facebook@4:5"…
			broadcaster->addDestination(e.section('@', 0, 0));
			if (e.contains('@') && !broadcaster->destinations().isEmpty())
				broadcaster->destinations().last().format = e.section('@', 1);
		}
	if (cli.isSet(habFile))
		habillage->load(cli.value(habFile));
	else if (useDemo || !habillage->load(habillagePath)) // first start: one example of each graphic
		for (int k : {0, 1, 2, 3, 4, 5, int(GraphicKind::Text)})
			habillage->add(Habillage::example(GraphicKind(k)));
	if (cli.isSet(catOpt)) {
		const int c = cli.isSet(catDesigns)
				      ? writeDesigns(habillage, cli.value(catOpt), QImage(cli.value(catBack)))
				      : writeCatalogue(habillage, cli.value(catOpt), QImage(cli.value(catBack)));
		delete broadcaster;
		delete habillage;
		delete mixer;
		delete studio;
		delete guestHub;
		return c;
	}
	auto *modes = new Modes(studio, broadcaster, habillage);
	const QString modesPath = QFileInfo(projectPath).absolutePath() + "/modes.json";
	if (!useDemo)
		modes->load(modesPath);
	modes->apply(modes->currentIndex());
	auto *vertical = new Vertical(s.width, s.height, habillage);
	const QString verticalPath = QFileInfo(projectPath).absolutePath() + "/vertical.json";
	if (!useDemo)
		vertical->load(verticalPath);
	if (cli.isSet(vertOn))
		vertical->setEnabled(true);
	broadcaster->setVertical(vertical);
	if (cli.isSet(deskTest) || cli.isSet(recTest) || cli.isSet(dirTest) || cli.isSet(followOpt) || cli.isSet(liveTest)) {
		// Inputs 1 and 2 of the test desk also go alone on tracks 2 and 3.
		const int first = int(mixer->mics().size());
		if (mixer->addDeskInputs(desk::testDeviceName(), {0, 1, 2, 3}, false) == 4) {
			mixer->setTrack(mixer->mics()[first], 2);
			mixer->setTrack(mixer->mics()[first + 1], 3);
			for (int i = 2; i < 4; ++i)
				AudioMixer::setVolumeDb(mixer->mics()[first + i], -12.0f);
		}
	}
	auto *transcriber = new Transcriber;
	const QString transcriberPath = QFileInfo(projectPath).absolutePath() + "/sous-titres.json";
	transcriber->load(transcriberPath);
	auto *director = new AutoDirector(studio, mixer);
	const QString directorPath = QFileInfo(projectPath).absolutePath() + "/realisateur.json";
	if (!useDemo)
		director->load(directorPath);
	if (cli.isSet(dirTest) || cli.isSet(followOpt)) {
		// Input n of the test desk calls shot n+1; shot 1 is the wide shot.
		auto &r = director->rules();
		const auto &shots = studio->shots();
		for (int i = 0; i < 4 && i + 1 < shots.size(); ++i)
			r.voiceShot[QString(T("Entrée %1")).arg(i + 1)] = shots[i + 1].name;
		r.wideShot = shots.isEmpty() ? QString() : shots[0].name;
		r.minShotMs = 1500;
		if (cli.isSet(followOpt) && shots.size() > 1) {
			// One PTZ camera films inputs 1 and 2: it turns to the one speaking.
			Ptz::setSettings(shots[1].input, {PtzSettings::ViscaIp, "127.0.0.1", cli.value(followOpt).toInt()});
			r.voiceShot[QString(T("Entrée %1")).arg(2)] = shots[1].name;
			r.voicePreset[QString(T("Entrée %1")).arg(1)] = 0;
			r.voicePreset[QString(T("Entrée %1")).arg(2)] = 1;
			r.moveMs = 1000;
		}
	}
	modes->setAi(director, transcriber); // from now on, choosing a mode sets the AI too
	if (cli.isSet(modeOpt)) {
		QObject::connect(modes, &Modes::aiApplied, modes, [](const QString &s) {
			printf("mode : %s\n", qPrintable(s));
			fflush(stdout);
		});
		for (int i = 0; i < modes->list().size(); ++i)
			if (modes->list()[i].id == cli.value(modeOpt))
				modes->apply(i);
	}
	broadcaster->setRecordTracks(mixer->usedTracks());
	QObject::connect(mixer, &AudioMixer::changed, broadcaster,
			 [mixer, broadcaster] { broadcaster->setRecordTracks(mixer->usedTracks()); });
	auto *moments = new Moments;
	const QString momentsPath = QFileInfo(projectPath).absolutePath() + "/moments.json";
	if (!useDemo)
		moments->load(momentsPath);
	QObject::connect(broadcaster, &Broadcaster::momentFileSaved, moments, &Moments::fileSaved);
	if (!useDemo)
		QObject::connect(moments, &Moments::changed, moments, [moments, momentsPath] { moments->save(momentsPath); });
	if (cli.isSet(onAir))
		for (const QString &id : cli.value(onAir).split(',', Qt::SkipEmptyParts))
			for (int i = 0; i < habillage->graphics().size(); ++i)
				if (Habillage::kindId(habillage->graphics()[i].kind) == id.trimmed()) {
					habillage->setOnAir(i, true);
					if (habillage->graphics()[i].kind != GraphicKind::Image &&
					    habillage->graphics()[i].kind != GraphicKind::Text) // images and texts: all
						break;
				}
	// The project is saved after every change and when the app closes.
	if (!useDemo) {
		QObject::connect(studio, &Studio::shotsChanged, [studio, projectPath] { studio->save(projectPath); });
		QObject::connect(studio, &Studio::layoutChanged, [studio, projectPath] { studio->save(projectPath); });
		QObject::connect(studio, &Studio::libraryChanged, [studio, projectPath] { studio->save(projectPath); });
		QObject::connect(studio, &Studio::transitionChanged, [studio, projectPath] { studio->save(projectPath); });
		QObject::connect(mixer, &AudioMixer::changed, [mixer, audioPath] { mixer->save(audioPath); });
		QObject::connect(broadcaster, &Broadcaster::stateChanged,
				 [broadcaster, diffusionPath] { broadcaster->save(diffusionPath); });
		QObject::connect(modes, &Modes::changed, [modes, modesPath] { modes->save(modesPath); });
		QObject::connect(vertical, &Vertical::changed, [vertical, verticalPath] { vertical->save(verticalPath); });
		QObject::connect(habillage, &Habillage::changed,
				 [habillage, habillagePath] { habillage->save(habillagePath); });
	}

	int code = 0;
	if (cli.isSet(dirTest)) {
		QObject::connect(director, &AutoDirector::decided, director, [studio](const QString &why) {
			printf("%s  (antenne : %s)\n", qPrintable(why), qPrintable(studio->shots()[studio->program()].name));
			fflush(stdout);
		});
		director->setEnabled(true);
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < cli.value(dirTest).toInt() * 1000)
			QCoreApplication::processEvents();
		director->setEnabled(false);
	} else if (cli.isSet(ptzTest)) {
		// The first camera, driven by VISCA over IP to a local listener.
		obs_source_t *cam = studio->shots().isEmpty() ? nullptr : studio->shots().first().input;
		if (cam) {
			Ptz::setSettings(cam, {PtzSettings::ViscaIp, "127.0.0.1", cli.value(ptzTest).toInt()});
			Ptz ptz;
			ptz.setCamera(cam);
			ptz.move(-1.0f, 0.5f);
			ptz.move(0, 0);
			ptz.zoom(1.0f);
			ptz.zoom(0);
			ptz.preset(2, false);
			ptz.preset(2, true);
			ptz.autoFocus();
			QElapsedTimer t;
			t.start();
			while (t.elapsed() < 300)
				QCoreApplication::processEvents();
		}
		code = cam ? 0 : 1;
	} else if (cli.isSet(scriptTest)) {
		appsettings::set("scripts/actifs", QStringList());
		ScriptHost host(studio, habillage, broadcaster);
		QObject::connect(&host, &ScriptHost::logged, [](const QString &l) { printf("%s\n", qPrintable(l)); fflush(stdout); });
		QFile f(cli.value(report));
		f.open(QIODevice::ReadOnly);
		const QString err = host.runText(QFileInfo(f).fileName(), QString::fromUtf8(f.readAll()));
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < cli.value(scriptTest).toInt() * 1000)
			QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
		printf("programme : %d, graphiques à l'antenne :", studio->program() + 1);
		for (int i = 0; i < habillage->graphics().size(); ++i)
			if (habillage->graphics()[i].onAir)
				printf(" %d", i + 1);
		printf("\n");
		code = err.isEmpty() ? 0 : 1;
	} else if (cli.isSet(undoTest)) {
		UndoStack undo;
		studio->setUndo(&undo);
		habillage->setUndo(&undo);
		auto names = [&] {
			QStringList n;
			for (const Shot &sh : studio->shots())
				n << sh.name;
			return n.join('|') + QString(" / %1 graphiques").arg(habillage->graphics().size());
		};
		const QString start = names();
		studio->removeShot(2);
		studio->renameShot(0, "Large A");
		studio->renameShot(0, "Large B"); // merges with the previous step
		habillage->add(Habillage::example(GraphicKind::Text));
		habillage->remove(0);
		const QString changed = names();
		while (undo.canUndo())
			undo.undo();
		const QString undone = names();
		while (undo.canRedo())
			undo.redo();
		const QString redone = names();
		printf("depart   : %s\nmodifie  : %s\nannule   : %s\nretabli  : %s\n", qPrintable(start), qPrintable(changed),
		       qPrintable(undone), qPrintable(redone));
		code = (undone == start && redone == changed) ? 0 : 1;
		studio->setUndo(nullptr);
		habillage->setUndo(nullptr);
	} else if (cli.isSet(remoteTest)) {
		appsettings::set("telecommande/code", "0000"); // the test needs a known code
		Remote remote(studio, habillage, broadcaster);
		remote.setEngine(&engine);
		remote.setMixer(mixer);
		remote.setDirector(director);
		// STUDIOSPACE_TEST_VOIX="Entrée 1=Grace,Entrée 4=Nadia": voices paired with shots, for « qui parle ».
		for (const QString &pair : qEnvironmentVariable("STUDIOSPACE_TEST_VOIX").split(',', Qt::SkipEmptyParts))
			director->rules().voiceShot.insert(pair.section('=', 0, 0), pair.section('=', 1));
		// STUDIOSPACE_CAMERA=demo or blackmagic:host: the 2nd shot's camera is driven (tests of « Réglages caméra »).
		if (qEnvironmentVariableIsSet("STUDIOSPACE_CAMERA") && studio->shots().size() > 1) {
			const QString spec = qEnvironmentVariable("STUDIOSPACE_CAMERA");
			const int at = spec.indexOf(':');
			camcontrol::setAddress(studio->shots()[1].input, {at < 0 ? spec : spec.left(at), at < 0 ? QString() : spec.mid(at + 1)});
		}
		QString why;
		if (!remote.setEnabled(true, &why)) {
			fprintf(stderr, "télécommande : %s\n", qPrintable(why));
			code = 1;
		} else {
			printf("télécommande : %s\n", qPrintable(remote.url()));
			// STUDIOSPACE_TEST_4G=1: the internet link too, through the relay built in the app.
			if (qEnvironmentVariableIsSet("STUDIOSPACE_TEST_4G")) {
				guestHub->useLocalRelay();
				appsettings::set("telecommande/relais", guestHub->relayUrl());
				remote.link()->setEnabled(true);
				printf("4G : %s\n", qPrintable(remote.link()->link(remote.pin())));
				QObject::connect(remote.link(), &RemoteLink::changed, [&remote] {
					printf("4G : %d téléphone(s)\n", remote.link()->phones());
					fflush(stdout);
				});
			}
			fflush(stdout);
			QElapsedTimer t;
			t.start();
			while (t.elapsed() < cli.value(remoteTest).toInt() * 1000)
				QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
			remote.setEnabled(false);
		}
	} else if (cli.isSet(snap)) {
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 1500)
			QCoreApplication::processEvents();
		code = engine.snapshot(cli.value(snap)) ? 0 : 1;
	} else if (cli.isSet(clapOpt)) {
		const QStringList files = cli.value(catBack).split(',', Qt::SkipEmptyParts);
		QVector<obs_source_t *> src;
		for (int i = 0; i < files.size(); ++i) {
			obs_data_t *st = obs_data_create();
			obs_data_set_string(st, "local_file", files[i].toUtf8().constData());
			obs_data_set_bool(st, "looping", false);
			src.push_back(obs_source_create("ffmpeg_source", qPrintable(QString("Clap %1").arg(i + 1)), st, nullptr));
			obs_data_release(st);
			obs_source_set_sync_offset(src.last(), 300 * 1000000); // must be ignored while measuring
			obs_set_output_source(40 + i, src.last());
		}
		code = 1;
		if (src.size() >= 2) {
			ClapSync clap(&engine);
			bool done = false;
			QObject::connect(&clap, &ClapSync::finished, [&](bool) { done = true; });
			clap.start(src[0], QVector<obs_source_t *>(src.begin() + 1, src.end()), 4500);
			QElapsedTimer t;
			t.start();
			while (!done && t.elapsed() < 8000)
				QCoreApplication::processEvents();
			for (const ClapSync::Result &r : clap.results())
				printf("CLAP %s : entendu %d, décalage %d ms (avant %d ms), image %d\n", obs_source_get_name(r.mic), r.heard,
				       r.offsetMs, r.oldMs, clap.usedPicture());
			printf("CLAP caméra garde %d ms\n", int(obs_source_get_sync_offset(src[0]) / 1000000));
			code = done ? 0 : 1;
		}
		for (int i = 0; i < src.size(); ++i) {
			obs_set_output_source(40 + i, nullptr);
			obs_source_release(src[i]);
		}
	} else if (cli.isSet(camColOpt)) {
		const QString dir = cli.value(camColOpt);
		QDir().mkpath(dir);
		const QStringList files = cli.value(catBack).split(',', Qt::SkipEmptyParts);
		QVector<obs_source_t *> cams;
		for (int i = 0; i < files.size(); ++i) {
			obs_data_t *st = obs_data_create();
			obs_data_set_string(st, "file", files[i].toUtf8().constData());
			cams.push_back(obs_source_create("image_source", qPrintable(QString("CAM %1").arg(i + 1)), st, nullptr));
			obs_data_release(st);
			obs_source_inc_active(cams.last());
		}
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 1500)
			QCoreApplication::processEvents();
		code = 1;
		if (cams.size() >= 2) {
			auto save = [&](const QString &name, bool amb) {
				QImage a = livegrade::picture(&engine, cams[0], 640, amb), b = livegrade::picture(&engine, cams[1], 640, amb);
				QImage o(1296, 360, QImage::Format_RGB32);
				o.fill(QColor("#070B24"));
				QPainter pa(&o);
				pa.drawImage(0, 0, a);
				pa.drawImage(656, 0, b);
				pa.end();
				o.save(dir + "/" + name);
			};
			save("1_avant.png", true);
			double before = 0, after = 0;
			const bool ok = livegrade::matchCamera(&engine, cams[0], cams[1], &before, &after);
			printf("égaliser CAM 2 sur CAM 1 : écart %.1f %% → %.1f %%\n", before * 100, after * 100);
			save("2_egalisees.png", true);
			obs_data_t *amb = obs_data_create();
			livegrade::loadAmbiance("culte", amb);
			livegrade::applyAmbiance(cams, amb);
			obs_data_release(amb);
			QThread::msleep(150);
			save("3_ambiance_culte.png", true);
			{
				CamerasColorDialog dlg(&engine, cams);
				dlg.chooseAmbiance("culte");
				dlg.show();
				QElapsedTimer t2;
				t2.start();
				while (t2.elapsed() < 1500)
					QCoreApplication::processEvents();
				dlg.matchAll();
				t2.restart();
				while (t2.elapsed() < 1200)
					QCoreApplication::processEvents();
				QThread::msleep(150);
				dlg.usePictures();
				QCoreApplication::processEvents();
				dlg.grab().save(dir + "/4_fenetre.png");
				printf("%s\n", qPrintable(dlg.matchReport()));
			}
			code = ok && after < before * 0.4 ? 0 : 1;
			printf(code ? "ÉCHEC\n" : "OK\n");
		}
		for (obs_source_t *c : cams) {
			obs_source_dec_active(c);
			obs_source_release(c);
		}
	} else if (cli.isSet(srcTest)) {
		// One source of the "Ajouter une source" screen, without the screen.
		const QString key = cli.value(srcTest).section('=', 0, 0), value = cli.value(srcTest).section('=', 1);
		code = 1;
		for (const SourceCategory &c : catalog::categories())
			if (c.key == key) {
				if (c.kind == SourceCategory::Unavailable) {
					fprintf(stderr, "indisponible : %s\n", qPrintable(c.missing));
					break;
				}
				QString id = c.sourceId;
				obs_data_t *st = catalog::settingsFor(c, value);
				obs_source_t *src = obs_source_create(id.toUtf8().constData(), "essai", st, nullptr);
				obs_data_release(st);
				if (!src)
					break;
				if (cli.isSet(gradeTest)) {
					obs_source_t *f = obs_source_create_private(grade::kId, "StudioSpace · Étalonnage", nullptr);
					obs_data_t *gs = obs_source_get_settings(f);
					grade::applyLook(gs, cli.value(gradeTest));
					obs_data_set_int(gs, "mask_shape", 2);
					obs_data_set_double(gs, "mask_w", 0.5);
					obs_data_set_double(gs, "mask_h", 0.8);
					obs_data_set_double(gs, "mask_feather", 0.05);
					obs_source_update(f, gs);
					obs_data_release(gs);
					obs_source_filter_add(src, f);
					obs_source_release(f);
				}
				if (cli.isSet(keyTest) || cli.isSet(gradeTest)) {
					// Through the real program chain: the keyed shot over the first test shot.
					if (cli.isSet(keyTest))
						SourceTuneDialog::setGreenScreen(src, true);
					obs_scene_add(obs_scene_from_source(studio->shotSource(0)), src);
					studio->setPreview(0);
					studio->cut();
				}
				obs_source_inc_active(src);
				QElapsedTimer t;
				t.start();
				uint32_t w = 0;
				while (t.elapsed() < 15000 && (w = obs_source_get_width(src)) == 0)
					QCoreApplication::processEvents();
				while (t.elapsed() < (key == "web" ? 10000 : 4000)) // a web page needs time to load
					QCoreApplication::processEvents();
				const uint32_t h = obs_source_get_height(src);
				printf("source %s : %ux%u après %lld ms\n", qPrintable(key), w, h, t.elapsed());
				if (w && h) {
					const QImage img = (cli.isSet(keyTest) || cli.isSet(gradeTest)) ? engine.grabProgram(false) : engine.grabSource(src, int(w), int(h));
					code = !img.isNull() && img.save(cli.value(report)) ? 0 : 1;
				}
				obs_source_dec_active(src);
				obs_source_release(src);
				break;
			}
	} else if (cli.isSet(camSearch)) {
		CamFinder finder;
		bool done = false;
		QObject::connect(&finder, &CamFinder::finished, [&] { done = true; });
		finder.search();
		while (!done)
			QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
		printf("[");
		for (int i = 0; i < finder.found().size(); ++i) {
			const FoundCamera &c = finder.found()[i];
			printf("%s{\"type\": \"%s\", \"ip\": \"%s\", \"nom\": \"%s\", \"modele\": \"%s\"}", i ? ", " : "",
			       qPrintable(c.kind), qPrintable(c.ip), qPrintable(c.name), qPrintable(c.model));
		}
		printf("]\n");
		fflush(stdout);
	} else if (cli.isSet(netTest)) {
		// Recommended quality per platform for a measured (or given) speed.
		double up = cli.value(netTest).toDouble() * 1000;
		if (up <= 0) {
			NetTest test;
			bool done = false;
			QString err;
			QObject::connect(&test, &NetTest::finished, [&](double kbps, const QString &e) {
				up = kbps;
				err = e;
				done = true;
			});
			test.start();
			while (!done)
				QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
			if (up <= 0)
				fprintf(stderr, "test impossible : %s\n", qPrintable(err));
		}
		const LivePlan plan = broadcaster->recommend(up);
		printf("{\"envoi_kbps\": %.0f, \"qualite_kbps\": %d, \"total_kbps\": %d, \"ca_passe\": %s, \"destinations\": [",
		       up, plan.kbps, plan.totalKbps, plan.fits ? "true" : "false");
		for (int i = 0; i < plan.maxHeight.size(); ++i) {
			const Destination &d = broadcaster->destinations()[i];
			printf("%s{\"nom\": \"%s\", \"format\": \"%s\", \"hauteur_max\": %d, \"kbps\": %d}", i ? ", " : "",
			       qPrintable(d.name), qPrintable(d.format), plan.maxHeight[i], plan.destKbps[i]);
		}
		printf("]}\n");
		fflush(stdout);
		code = up > 0 ? 0 : 1;
	} else if (cli.isSet(liveTest)) {
		// A whole live to local servers, without a window: every destination at
		// once, then the numbers that matter on air (lost or late pictures).
		for (const QString &e : cli.value(liveDest).split(',', Qt::SkipEmptyParts)) {
			// "…=1080" at the end: highest picture for this server.
			const bool hasH = e.contains('=') && !e.section('=', -1).isEmpty() &&
					  e.section('=', -1).toInt() >= 0 && !e.section('=', -1).contains('/') &&
					  e.section('=', -1).at(0).isDigit();
			const QString url = hasH ? e.section('=', 0, -2) : e, h = hasH ? e.section('=', -1) : QString();
			// "…@1:1": picture shape for this server.
			QString url2 = url, fmt;
			if (url.contains('@') && Broadcaster::formats().contains(url.section('@', -1))) {
				fmt = url.section('@', -1);
				url2 = url.section('@', 0, -2);
			}
			broadcaster->addDestination("custom");
			Destination &d = broadcaster->destinations().last();
			if (!fmt.isEmpty())
				d.format = fmt;
			if (url2.startsWith("rtmp")) {
				d.server = url2.section('/', 0, -2);
				d.key = url2.section('/', -1);
			} else { // srt://, rist://, https:// (WHIP): the whole address
				d.server = url2;
			}
			d.name = QString("essai %1").arg(broadcaster->destinations().size());
			d.maxHeight = h.toInt();
		}
		const int secs = cli.value(liveTest).toInt();
		broadcaster->setVideoKbps(s.height > 1080 ? 25000 : 6000);
		QString err;
		const uint32_t lag0 = obs_get_lagged_frames(), tot0 = obs_get_total_frames();
		video_t *vo = obs_get_video();
		const uint32_t skip0 = video_output_get_skipped_frames(vo), vtot0 = video_output_get_total_frames(vo);
		if (!broadcaster->startStreaming(&err)) {
			fprintf(stderr, "direct impossible : %s\n", qPrintable(err));
			code = 1;
		} else {
			QElapsedTimer t;
			t.start();
			QVector<double> sum(broadcaster->destinations().size());
			int n = 0;
			QStringList cutLog; // states seen around the cut and the comeback
			int cutStep = 0;
			qint64 nextCaption = 1000;
			int captionsSent = 0;
			while (t.elapsed() < secs * 1000) {
				QCoreApplication::processEvents();
				if (cli.isSet(captionOpt) && t.elapsed() > nextCaption) {
					nextCaption += 2000;
					captionsSent += broadcaster->sendCaption(QString("%1 %2").arg(cli.value(captionOpt)).arg(nextCaption / 2000), 1.8);
				}
				if (cli.isSet(cutTest) && broadcaster->destinations().size() > 1) {
					auto states = [&] {
						QStringList l;
						for (const Destination &d : broadcaster->destinations())
							l << d.name + "=" + d.status;
						return l.join(" | ");
					};
					if (cutStep == 0 && t.elapsed() > secs * 1000 / 3) {
						cutStep = 1;
						broadcaster->setDestinationLive(0, false);
					} else if (cutStep == 1 && t.elapsed() > secs * 1000 / 3 + 1500) {
						cutStep = 2;
						cutLog << "apres_coupure: " + states();
					} else if (cutStep == 2 && t.elapsed() > secs * 2000 / 3) {
						cutStep = 3;
						QString e;
						if (!broadcaster->setDestinationLive(0, true, &e))
							cutLog << "retour_refuse: " + e;
					} else if (cutStep == 3 && t.elapsed() > secs * 2000 / 3 + 3000) {
						cutStep = 4;
						cutLog << "apres_retour: " + states();
					}
				}
				static qint64 last = 0;
				if (t.elapsed() - last >= 1000 && t.elapsed() > 3000) {
					last = t.elapsed();
					++n;
					for (int i = 0; i < sum.size(); ++i)
						sum[i] += broadcaster->destinations()[i].kbps;
				}
			}
			printf("{\"secondes\": %d, \"programme\": \"%dx%d\", \"images_rendu\": %u, \"images_rendu_en_retard\": %u, "
			       "\"images_sortie\": %u, \"images_sautees_encodage\": %u, \"destinations\": [",
			       secs, s.width, s.height, obs_get_total_frames() - tot0, obs_get_lagged_frames() - lag0,
			       video_output_get_total_frames(vo) - vtot0, video_output_get_skipped_frames(vo) - skip0);
			for (int i = 0; i < sum.size(); ++i) {
				const Destination &d = broadcaster->destinations()[i];
				obs_encoder_t *ve = d.output ? obs_output_get_video_encoder(d.output) : nullptr;
				printf("%s{\"nom\": \"%s\", \"etat\": \"%s\", \"image\": \"%ux%u\", \"debit_moyen_kbps\": %.0f, "
				       "\"images_envoyees\": %d, \"images_perdues\": %d}",
				       i ? ", " : "", qPrintable(d.name), qPrintable(d.status), ve ? obs_encoder_get_width(ve) : 0,
				       ve ? obs_encoder_get_height(ve) : 0, n ? sum[i] / n : 0.0,
				       d.output ? obs_output_get_total_frames(d.output) : 0,
				       d.output ? obs_output_get_frames_dropped(d.output) : 0);
			}
			printf("]}\n");
			if (cli.isSet(captionOpt))
				printf("sous-titres CC envoyes : %d\n", captionsSent);
			for (const QString &l : cutLog)
				printf("%s\n", qPrintable(l));
			fflush(stdout);
			broadcaster->stopStreaming();
			t.restart();
			while (t.elapsed() < 2000)
				QCoreApplication::processEvents();
		}
	} else if (cli.isSet(recTest)) {
		// Checks the whole recording chain, both pictures, without a window.
		broadcaster->setRecordFolder(cli.value(report));
		broadcaster->setRecordVertical(true);
		// Each camera in its own file + the programme log (multicam editing).
		IsoRecorder iso(studio, broadcaster);
		Replay replay(studio, broadcaster, &iso);
		replay.setAngle(1);
		replay.setSeconds(4);
		QString err;
		if (!broadcaster->startRecording(&err)) {
			fprintf(stderr, "enregistrement impossible : %s\n", qPrintable(err));
			code = 1;
		} else {
			QElapsedTimer t;
			t.start();
			bool momentDone = false;
			qint64 nextCut = 1500;
			int cuts = 0;
			bool replayDone = false, replayShot = false, growDone = false;
			edit::Project growing;
			qint64 replayAt = 0;
			while (t.elapsed() < cli.value(recTest).toInt() * 1000) {
				QCoreApplication::processEvents();
				// At 60 %: a 4 s replay of camera 2, half speed; picture 1.5 s later.
				if (!replayDone && t.elapsed() > cli.value(recTest).toInt() * 600) {
					replayDone = true;
					QString rerr;
					if (!replay.play(&rerr))
						fprintf(stderr, "ralenti : %s\n", qPrintable(rerr));
					replayAt = t.elapsed();
				}
				if (replayDone && !replayShot && t.elapsed() > replayAt + 1500) {
					replayShot = true;
					engine.grabProgram(false).save(cli.value(report) + "/ralenti.png");
					printf("ralenti à l'antenne : %s\n", studio->insertOnAir() ? "oui" : "non");
					fflush(stdout);
				}
				// At 80 %: the recording opened for editing while it goes on.
				if (!growDone && t.elapsed() > cli.value(recTest).toInt() * 800) {
					growDone = true;
					growing = edit::fromRecording(broadcaster->lastRecording());
					const edit::Project &gp = growing;
					printf("pendant l'enregistrement (%lld ms) : montage de %lld ms, %d clips, %d angles\n",
					       (long long)broadcaster->recordMs(), (long long)gp.duration(), int(gp.clips.size()),
					       int(gp.angles.size()));
					edit::Renderer r;
					r.render(gp, std::max<qint64>(0, gp.duration() - 1500), 640, 360).save(cli.value(report) + "/pendant.png");
				}
				// A change of shot every 1.5 s, cut and transition in turn (not during the replay).
				if (t.elapsed() > nextCut && studio->shots().size() > 1 && !replay.playing()) {
					nextCut += 1500;
					studio->setPreview((studio->program() + 1) % int(studio->shots().size()));
					if (cuts++ % 2)
						studio->autoTransition();
					else
						studio->cut();
				}
				// Halfway: a ★, which must give one clip per picture.
				if (!momentDone && t.elapsed() > cli.value(recTest).toInt() * 500) {
					momentDone = true;
					moments->begin(engine.grabProgram(false).scaled(480, 270), broadcaster->momentsFolder(),
						       broadcaster->momentSeconds());
					if (!broadcaster->saveMoment())
						fprintf(stderr, "moment fort : mémoire non prête\n");
				}
			}
			broadcaster->stopRecording();
			t.restart();
			while (t.elapsed() < 5000)
				QCoreApplication::processEvents();
			printf("fichier : %s\n", qPrintable(broadcaster->lastRecording()));
			printf("caméras : %s\n", qPrintable(IsoRecorder::logFileFor(broadcaster->lastRecording())));
			if (growDone) {
				const qint64 before = growing.duration();
				const qint64 added = edit::refreshFromRecording(growing);
				printf("actualiser : %lld ms -> %lld ms (+%lld), %d clips\n", (long long)before,
				       (long long)growing.duration(), (long long)added, int(growing.clips.size()));
			}
			// The editing project rebuilt from it (multicam).
			const edit::Project mp = edit::fromRecording(broadcaster->lastRecording());
			printf("montage : %d angles\n", int(mp.angles.size()));
			for (const QString &a : mp.angles)
				printf("  angle %s  synchro %lld ms\n", qPrintable(mp.angleName(a)),
				       (long long)mp.mediaById(a)->syncMs);
			for (const edit::Clip &c : mp.clips)
				printf("  piste %d  %6lld-%6lld  %-22s in %6lld  %s %lld\n", c.track, (long long)c.start,
				       (long long)c.end(), qPrintable(mp.angleName(c.mediaId)), (long long)c.in,
				       qPrintable(c.transition), (long long)c.transitionMs);
			const QString proj = QFileInfo(broadcaster->lastRecording()).absolutePath() + "/multicam.studiomontage";
			mp.save(proj);
			for (const Moment &m : moments->list())
				printf("moment : %s | %s\n", qPrintable(m.path), qPrintable(m.vpath));
		}
	} else if (cli.isSet(vsnap)) {
		vertical->setEnabled(true);
		QElapsedTimer t;
		t.start();
		while (t.elapsed() < 1500)
			QCoreApplication::processEvents();
		const QImage img = engine.grabSource(vertical->source(), vertical->width(), vertical->height());
		code = !img.isNull() && img.save(cli.value(vsnap)) ? 0 : 1;
	} else if (cli.isSet(bench)) {
		code = runBench(engine, *studio, cli.value(bench).toInt(), cli.value(report));
	} else {
		bool addCamera = false;
		if (cli.isSet(wizardShots)) {
			WelcomeWizard wiz(modes, vertical, broadcaster);
			return wiz.captureSteps(cli.value(wizardShots));
		}
		if ((!useDemo && WelcomeWizard::needed()) || cli.isSet(wizardOpt)) {
			WelcomeWizard wiz(modes, vertical, broadcaster);
			wiz.exec();
			addCamera = wiz.addCameraNow();
		}
		RegieWindow w(&engine, studio, mixer, broadcaster, habillage, modes, vertical, moments, transcriber, director);
		w.show();
		// macOS asks once whether StudioSpace may film (OBS asks at its first
		// start too). Cameras of the saved project are reopened once allowed.
		// After an update macOS can keep refusing the camera to the new version
		// (new signature) without asking: its answer is forgotten once per version.
		if (platform::cameraAccess() == platform::CameraAccess::Denied
		    && appsettings::get("camera/reinit").toString() != QStringLiteral(STUDIOSPACE_BUILD)) {
			appsettings::set("camera/reinit", QStringLiteral(STUDIOSPACE_BUILD));
			platform::resetCameraAccess();
		}
		if (platform::cameraAccess() == platform::CameraAccess::NotAsked)
			platform::requestCameraAccess([](bool granted) {
				if (!granted)
					return;
				obs_enum_sources(
					[](void *, obs_source_t *src) {
						const char *id = obs_source_get_unversioned_id(src);
						if (id && QByteArray(id).contains("avcapture")) {
							obs_data_t *none = obs_data_create();
							obs_source_update(src, none);
							obs_data_release(none);
						}
						return true;
					},
					nullptr);
			});
		if (cli.isSet(elementsShots)) {
			code = runElementsCaptures(studio, mixer, habillage, &engine, broadcaster, &w, cli.value(elementsShots),
						   cli.value(catBack).split(',', Qt::SkipEmptyParts));
		} else if (cli.isSet(scenesShots)) {
			// Same tidy shutdown as a normal run below: the scene items
			// (and their frames) go before libobs does.
			code = runSceneCaptures(studio, &w, cli.value(scenesShots),
						cli.value(catBack).split(',', Qt::SkipEmptyParts));
		} else {
		// Captures without a window manager: the whole screen.
		if (qEnvironmentVariableIsSet("STUDIOSPACE_PLEIN_ECRAN"))
			w.setGeometry(QGuiApplication::primaryScreen()->geometry());
		if (addCamera)
			QTimer::singleShot(400, &w, [&w] { w.openAddSource(); });
		if (cli.isSet(montageOpt)) {
			broadcaster->setRecordFolder(QFileInfo(cli.value(montageOpt)).absolutePath());
			QTimer::singleShot(1200, &w, [&w] { w.openMontage(); });
		}
		if (cli.isSet(ecransTest)) {
			const QStringList vues = cli.value(ecransVues).split(',', Qt::SkipEmptyParts);
			if (vues.contains("multiview"))
				QTimer::singleShot(300, &w, [&w] { w.openMultiviewForTest(); });
			if (vues.contains("habillage"))
				QTimer::singleShot(400, &w, [&w, &engine, habillage, broadcaster] {
					auto *d = new HabillageDialog(habillage, &engine, broadcaster, &w);
					d->setAttribute(Qt::WA_DeleteOnClose);
					d->show();
				});
			const int n = cli.value(ecransTest).toInt();
			const QString rep = cli.value(report);
			QTimer::singleShot(500, &w, [&engine, n, rep] {
				runScreensBench(engine, n, rep);
				QApplication::quit();
			});
		}
		if (cli.isSet(shot)) {
			const QString path = cli.value(shot);
			QTimer::singleShot(2500, &w, [&w, path] {
				w.grab().save(path);
				QApplication::quit();
			});
		}
		code = app.exec();
		}
		sdiout::stop();
		virtualcam::stop();
	}
	if (!useDemo) {
		studio->save(projectPath);
		mixer->save(audioPath);
		broadcaster->save(diffusionPath);
		habillage->save(habillagePath);
		modes->save(modesPath);
		vertical->save(verticalPath);
		director->save(directorPath);
	}
	transcriber->save(transcriberPath);
	delete transcriber;
	delete director;
	// The broadcaster's outputs read the vertical picture's video: stop and
	// release them before that video goes away.
	delete modes;
	delete broadcaster;
	delete vertical;
	delete habillage;
	delete moments;
	delete mixer;
	delete studio;
	delete guestHub;
	return code;
}
