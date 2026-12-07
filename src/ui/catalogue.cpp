#include "catalogue.h"
#include "i18n.h"
#include "core/habillage.h"
#include "core/habillagestyles.h"
#include <QDir>
#include <QFontMetricsF>
#include <QPainter>
#include <cstdio>

namespace {

QImage canvasWith(const QSize &size, const QImage &backdrop)
{
	QImage img(size, QImage::Format_ARGB32_Premultiplied);
	QPainter p(&img);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	if (backdrop.isNull()) {
		QLinearGradient grad(0, 0, size.width(), size.height());
		grad.setColorAt(0, QColor("#1B2550"));
		grad.setColorAt(1, QColor("#05081C"));
		p.fillRect(img.rect(), grad);
	} else {
		const QSizeF fill = QSizeF(backdrop.size()).scaled(QSizeF(size), Qt::KeepAspectRatioByExpanding);
		p.drawImage(QRectF((size.width() - fill.width()) / 2, (size.height() - fill.height()) / 2, fill.width(),
				   fill.height()),
			    backdrop);
	}
	return img;
}

// A small numbered caption in the corner, so each picture says which look it is.
void caption(QPainter &p, const QSize &size, int n, const QString &label)
{
	const double s = size.height() / 1080.0;
	QFont f("Sora");
	f.setPixelSize(int(26 * s));
	f.setWeight(QFont::Bold);
	const QString t = QString("%1 · %2").arg(n, 2, 10, QChar('0')).arg(label);
	const double w = QFontMetricsF(f).horizontalAdvance(t) + 40 * s;
	const QRectF r(size.width() - w - 30 * s, 26 * s, w, 50 * s);
	p.save();
	p.setOpacity(1);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(7, 11, 36, 215));
	p.drawRoundedRect(r, 25 * s, 25 * s);
	p.setPen(Qt::white);
	p.setFont(f);
	p.drawText(r, Qt::AlignCenter, t);
	p.restore();
}

bool save(const QImage &img, const QString &path)
{
	QDir().mkpath(QFileInfo(path).absolutePath());
	return img.save(path);
}

} // namespace

int writeCatalogue(Habillage *h, const QString &dir, const QImage &backdrop)
{
	const QSize size = h->canvasSize();
	int count = 0;
	// The 50 ready graphics, each on the programme picture.
	QHash<QString, int> perGroup;
	const auto &lib = hstyle::library();
	for (const hstyle::LibraryItem &it : lib) {
		const int n = ++perGroup[it.group];
		QImage img = canvasWith(size, backdrop);
		{
			QPainter p(&img);
			Graphic g = it.g;
			g.onAir = true;
			h->paintOne(p, size, g, 1);
			caption(p, size, n, it.label);
		}
		count += save(img, QString("%1/%2/%3.png").arg(dir, it.group).arg(n, 2, 10, QChar('0')));
	}
	// The 20 room screens and the 10 speaker returns.
	Graphic verse = Habillage::example(GraphicKind::Verse);
	verse.anim = 1;
	verse.onAir = true;
	const auto screens = hstyle::screenLooks();
	for (int i = 0; i < screens.size(); ++i) {
		QImage img(size, QImage::Format_ARGB32_Premultiplied);
		{
			QPainter p(&img);
			hstyle::paintScreen(p, size, screens[i].id, &verse, 1, h->logo(), h->ribbon());
			caption(p, size, i + 1, screens[i].label);
		}
		count += save(img, QString("%1/salle/%2.png").arg(dir).arg(i + 1, 2, 10, QChar('0')));
	}
	hstyle::ReturnInfo info;
	info.clock = "10:42";
	info.live = true;
	info.liveMs = (47 * 60 + 12) * 1000;
	info.note = T("Encore 5 minutes, puis la prière");
	info.verseRef = verse.title;
	info.verseText = verse.text;
	info.nextRef = "Romains 8:28";
	info.nextText = "Nous savons, du reste, que toutes choses concourent au bien de ceux qui aiment Dieu.";
	info.name = "Pasteur Jean Kabasele · Message du dimanche";
	info.program = canvasWith(size, backdrop);
	{
		QPainter p(&info.program);
		Graphic v = verse;
		h->paintOne(p, size, v, 1);
	}
	const auto returns = hstyle::returnLooks();
	for (int i = 0; i < returns.size(); ++i) {
		QImage img(size, QImage::Format_ARGB32_Premultiplied);
		{
			QPainter p(&img);
			hstyle::paintReturn(p, size, returns[i].id, info, h->logo());
			caption(p, size, i + 1, returns[i].label);
		}
		count += save(img, QString("%1/retour/%2.png").arg(dir).arg(i + 1, 2, 10, QChar('0')));
	}
	// The 30 entrances of the verse, frame by frame at 30 images per second:
	// the entrance, a short hold, then the classic exit.
	Graphic anim = verse;
	anim.title = "Matthieu 11:28";
	anim.text = "Venez à moi, vous tous qui êtes fatigués et chargés, et je vous donnerai du repos.";
	anim.tag = "Verset";
	const auto &anims = hstyle::animations();
	int frame = 0;
	for (int i = 0; i < anims.size(); ++i) {
		anim.animIn = anims[i].id;
		anim.animOut = "fondu";
		const int in = anims[i].ms, hold = 900, out = 500, gap = 250;
		for (int t = 0; t < in + hold + out + gap; t += 33) {
			QImage img = canvasWith(size, backdrop);
			{
				QPainter p(&img);
				Graphic g = anim;
				float a = 1;
				if (t < in) {
					g.onAir = true;
					a = float(t) / in;
				} else if (t < in + hold) {
					g.onAir = true;
				} else if (t < in + hold + out) {
					g.onAir = false;
					a = 1 - float(t - in - hold) / out;
				} else {
					a = 0;
				}
				if (a > 0)
					h->paintOne(p, size, g, a);
				caption(p, size, i + 1, anims[i].label);
			}
			save(img.scaled(size / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
			     QString("%1/animations/%2.png").arg(dir).arg(frame++, 5, 10, QChar('0')));
		}
		++count;
	}
	printf("catalogue : %d images, %d images d'animation dans %s\n", count, frame, qPrintable(dir));
	return 0;
}

int writeDesigns(Habillage *h, const QString &dir, const QImage &backdrop)
{
	const QSize size = h->canvasSize();
	// The 50 composed designs (the 20 earlier ones are in --catalogue).
	const auto designs = hstyle::composedDesigns();
	Graphic v = Habillage::example(GraphicKind::Verse);
	v.title = "Jean 3:16";
	v.text = "Car Dieu a tant aimé le monde qu'il a donné son Fils unique, afin que quiconque croit en lui ne "
		 "périsse point, mais qu'il ait la vie éternelle.";
	v.tag = "Verset du jour";
	v.onAir = true;
	// Three sets of colours, to show every design works with the team's own.
	struct Set {
		const char *folder;
		Perso perso;
	};
	QVector<Set> sets(3);
	sets[0].folder = "charte";
	sets[1].folder = "vert_or";
	sets[1].perso.fill = QColor("#06281F");
	sets[1].perso.fill2 = QColor("#0E5A43");
	sets[1].perso.accent = QColor("#1FA37A");
	sets[1].perso.accent2 = QColor("#F2B233");
	sets[1].perso.light = QColor("#BFF0DC");
	sets[2].folder = "bordeaux_creme";
	sets[2].perso.fill = QColor("#3A0B1E");
	sets[2].perso.fill2 = QColor("#7A1838");
	sets[2].perso.accent = QColor("#C2185B");
	sets[2].perso.accent2 = QColor("#FF9E40");
	sets[2].perso.light = QColor("#FFE3C8");
	int count = 0, frame = 0;
	// Designs 1-20 coming in part by part: four moments of the entrance.
	{
		const auto first = hstyle::verseDesigns();
		const double steps[] = {0.25, 0.5, 0.75, 1.0};
		for (int i = 0; i < first.size(); ++i)
			for (int k = 0; k < 4; ++k) {
				Graphic g = v;
				g.style = first[i].id;
				g.animIn.clear();
				h->setFixedClock(1.7);
				QImage img = canvasWith(size, backdrop);
				{
					QPainter p(&img);
					h->paintOne(p, size, g, float(steps[k]));
				}
				count += save(img.scaled(size / 3, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
					      QString("%1/designs/entrees/%2_%3.png").arg(dir).arg(i + 1, 2, 10, QChar('0')).arg(k + 1));
			}
		if (qEnvironmentVariableIsSet("STUDIOSPACE_ENTREES_SEULES")) {
			h->setFixedClock(-1);
			return 0;
		}
	}
	for (const Set &set : sets)
		for (int i = 0; i < designs.size(); ++i) {
			Graphic g = v;
			g.style = designs[i].id;
			g.perso = set.perso;
			h->setFixedClock(1.7);
			QImage img = canvasWith(size, backdrop);
			{
				QPainter p(&img);
				h->paintOne(p, size, g, 1);
				caption(p, size, i + 21, designs[i].label);
			}
			count += save(img, QString("%1/designs/%2/%3.png").arg(dir, set.folder).arg(i + 21, 2, 10, QChar('0')));
		}
	// The room screen in « Le design du verset, en grand », for a few designs and colours.
	{
		const QStringList ids = {"coussin", "medaille_bleue", "fanion", "citation", "billet", "grand_titre",
					 "onglet_couleur", "arche_soleil", "crochets", "double_ruban"};
		int n = 0;
		for (const QString &sid : ids) {
			Graphic g = v;
			g.style = sid;
			g.anim = 1;
			g.perso = sets[n % 3].perso;
			hdraw::setClock(1.7);
			QImage img(size, QImage::Format_ARGB32_Premultiplied);
			{
				QPainter p(&img);
				hstyle::paintScreen(p, size, "design", &g, 1, h->logo(), h->ribbon());
			}
			count += save(img, QString("%1/designs/salle/%2.png").arg(dir).arg(++n, 2, 10, QChar('0')));
		}
	}
	// Every picture shape: the verse (with its subtitles under it) adapts.
	{
		const QStringList ids = {"aurore", "duo", "nuit_puce", "medaille_bleue", "billet", "bandeau_plein",
					 "grand_titre", "citation"};
		const QVector<QSize> shapes = {QSize(1920, 1080), QSize(1080, 1920), QSize(1440, 1080), QSize(1080, 1080),
					       QSize(1080, 1350)};
		const QStringList names = {"16x9", "9x16", "4x3", "1x1", "4x5"};
		Graphic sub = Habillage::example(GraphicKind::Subtitle);
		sub.text = "Nous allons lire ensemble le verset du jour.";
		sub.onAir = true;
		for (int f = 0; f < shapes.size(); ++f)
			for (int i = 0; i < ids.size(); ++i) {
				Graphic g = v;
				g.style = ids[i];
				h->setFixedClock(1.7);
				QImage img = canvasWith(shapes[f], backdrop);
				{
					QPainter p(&img);
					h->paintOne(p, shapes[f], sub, 1);
					h->paintOne(p, shapes[f], g, 1);
				}
				count += save(img, QString("%1/designs/formats/%2_%3.png").arg(dir, names[f]).arg(i + 1));
			}
	}
	if (qEnvironmentVariableIsSet("STUDIOSPACE_SANS_CLIP")) {
		h->setFixedClock(-1);
		printf("designs : %d images dans %s\n", count, qPrintable(dir));
		return 0;
	}
	// Clip: each design with its own entrance, 1.4 s on screen, then its exit.
	for (int i = 0; i < designs.size(); ++i) {
		Graphic g = v;
		g.style = designs[i].id;
		const QString in = hstyle::composedAnim(g.style, true), out = hstyle::composedAnim(g.style, false);
		// Same durations as on air: room for the parts to come one after the other.
		const int msIn = std::clamp(hstyle::animMs(in, 600), 1500, 2000);
		const int msOut = std::clamp(hstyle::animMs(out, 600), 1000, 1200);
		const int hold = 1300, gap = 200, total = msIn + hold + msOut + gap;
		for (int t = 0; t < total; t += 40) {
			h->setFixedClock(t / 1000.0);
			QImage f = canvasWith(size, backdrop);
			{
				QPainter p(&f);
				float a = 0;
				if (t < msIn) {
					g.onAir = true;
					a = float(t) / msIn;
				} else if (t < msIn + hold) {
					g.onAir = true;
					a = 1;
				} else if (t < msIn + hold + msOut) {
					g.onAir = false;
					a = 1 - float(t - msIn - hold) / msOut;
				}
				if (a > 0)
					h->paintOne(p, size, g, a);
				caption(p, size, i + 21, designs[i].label);
			}
			save(f.scaled(size / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
			     QString("%1/designs/clip/%2.png").arg(dir).arg(frame++, 5, 10, QChar('0')));
		}
	}
	h->setFixedClock(-1);
	printf("designs : %d images, %d images du clip dans %s\n", count, frame, qPrintable(dir));
	return 0;
}
