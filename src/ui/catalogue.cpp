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
	const auto designs = hstyle::verseDesigns();
	Graphic v = Habillage::example(GraphicKind::Verse);
	v.title = "Jean 3:16";
	v.text = "Car Dieu a tant aimé le monde qu'il a donné son Fils unique, afin que quiconque croit en lui ne "
		 "périsse point, mais qu'il ait la vie éternelle.";
	v.tag = "Verset du jour";
	v.onAir = true;
	int count = 0, frame = 0;
	for (int i = 0; i < designs.size(); ++i) {
		Graphic g = v;
		g.style = designs[i].id;
		h->setFixedClock(1.7);
		QImage img = canvasWith(size, backdrop);
		{
			QPainter p(&img);
			h->paintOne(p, size, g, 1);
			caption(p, size, i + 1, designs[i].label);
		}
		count += save(img, QString("%1/designs/%2.png").arg(dir).arg(i + 1, 2, 10, QChar('0')));
		// clip: 0.5 s entrance, 2.3 s on screen with the decorations moving
		g.animIn = "bas";
		for (int t = 0; t < 2800; t += 40) {
			h->setFixedClock(t / 1000.0);
			QImage f = canvasWith(size, backdrop);
			{
				QPainter p(&f);
				h->paintOne(p, size, g, std::min(1.f, t / 500.f));
				caption(p, size, i + 1, designs[i].label);
			}
			save(f.scaled(size / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
			     QString("%1/designs/clip/%2.png").arg(dir).arg(frame++, 5, 10, QChar('0')));
		}
	}
	h->setFixedClock(-1);
	printf("designs : %d images, %d images du clip dans %s\n", count, frame, qPrintable(dir));
	return 0;
}
