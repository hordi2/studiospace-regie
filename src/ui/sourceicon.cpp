#include "sourceicon.h"
#include "core/elementsource.h"
#include "sceneeditor.h"

#include <QHash>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace srcicon {

static QString settingString(obs_source_t *src, const char *name)
{
	obs_data_t *d = obs_source_get_settings(src);
	const QString v = QString::fromUtf8(obs_data_get_string(d, name));
	obs_data_release(d);
	return v;
}

static bool isAudioFile(const QString &path)
{
	static const QStringList ext = {"mp3", "wav", "m4a", "aac", "flac", "ogg", "opus", "aif", "aiff", "wma"};
	return ext.contains(path.section('.', -1).toLower());
}

QString key(obs_source_t *src)
{
	if (!src)
		return "source";
	const char *raw = obs_source_get_unversioned_id(src);
	const QString id = QString::fromUtf8(raw ? raw : "");
	const bool video = obs_source_get_output_flags(src) & OBS_SOURCE_VIDEO;

	if (obs_scene_from_source(src))
		return "scene";
	if (element::isElement(src))
		return "element";
	if (id == "studiospace_guest") {
		// The phone camera and the remote guest share the same input; the
		// « Ajouter une source » screen notes which one it was.
		obs_data_t *p = obs_source_get_private_settings(src);
		const QString kind = QString::fromUtf8(obs_data_get_string(p, "studiospace_kind"));
		obs_data_release(p);
		if (kind == "phone" || kind == "guest")
			return kind;
		const QString name = QString::fromUtf8(obs_source_get_name(src)).toLower();
		return name.contains("phone") || name.contains("téléphone") || name.contains("telephone") ? "phone" : "guest";
	}
	if (id == "studiospace_guest_audio")
		return "guest";
	if (id == "studiospace_desk_input")
		return "desk";
	if (id == "studiospace_ndi")
		return "ndi";

	if (!video) {
		if (id == "ffmpeg_source")
			return "music";
		if (id.contains("input_capture") || id == "alsa_input_capture")
			return "mic";
		if (id == "sck_audio_capture" && !settingString(src, "application").isEmpty())
			return "app";
		if (id == "wasapi_process_output_capture")
			return "app";
		return "speaker";
	}
	if (SceneEditor::isText(src) || id.startsWith("text_"))
		return "text";
	if (id == "image_source")
		return "photo";
	if (id.startsWith("slideshow"))
		return "slides";
	if (id == "color_source")
		return "color";
	if (id == "browser_source")
		return "web";
	if (id == "ffmpeg_source") {
		obs_data_t *d = obs_source_get_settings(src);
		const bool local = obs_data_get_bool(d, "is_local_file");
		const QString file = QString::fromUtf8(obs_data_get_string(d, local ? "local_file" : "input"));
		obs_data_release(d);
		if (local)
			return isAudioFile(file) ? "music" : "video";
		const QString scheme = file.section(':', 0, 0).toLower();
		if (scheme == "rtsp")
			return "ipcam";
		if (scheme == "srt" || scheme == "rtmp" || scheme == "rtmps" || scheme == "udp" || scheme == "rist")
			return "stream";
		return "web";
	}
	if (id == "game_capture")
		return "game";
	if (id == "window_capture" || id == "xcomposite_input")
		return "window";
	if (id == "screen_capture") {
		obs_data_t *d = obs_source_get_settings(src);
		const int type = int(obs_data_get_int(d, "type"));
		obs_data_release(d);
		return type == 0 ? "screen" : "window"; // 0 = display, 1 = window, 2 = application
	}
	if (id.contains("display_capture") || id.contains("monitor_capture") || id.startsWith("xshm") ||
	    id.contains("pipewire") && id.contains("screen"))
		return "screen";
	if (id.contains("syphon") || id.contains("spout"))
		return "window";
	if (id.contains("avcapture") || id.contains("av_capture") || id == "dshow_input" || id == "v4l2_input" ||
	    id.contains("decklink") || id.contains("capture") || id.contains("input"))
		return "camera";
	return "source";
}

QColor swatch(obs_source_t *src)
{
	if (!src || key(src) != "color")
		return {};
	obs_data_t *d = obs_source_get_settings(src);
	const quint32 abgr = quint32(obs_data_get_int(d, "color"));
	obs_data_release(d);
	return QColor(int(abgr & 0xff), int((abgr >> 8) & 0xff), int((abgr >> 16) & 0xff));
}

// The family colour of the tile, top and bottom of the gradient.
static QPair<QColor, QColor> family(const QString &k)
{
	if (k == "camera" || k == "ipcam" || k == "ndi" || k == "phone" || k == "guest")
		return {QColor("#4F8BFF"), QColor("#2347D6")};
	if (k == "screen" || k == "window" || k == "game")
		return {QColor("#8B7CFF"), QColor("#4B3BD1")};
	if (k == "video" || k == "stream")
		return {QColor("#FF5A6E"), QColor("#C81E3F")};
	if (k == "photo" || k == "slides")
		return {QColor("#FFB23E"), QColor("#E5731A")};
	if (k == "text")
		return {QColor("#C77DFF"), QColor("#8A2BD8")};
	if (k == "web")
		return {QColor("#2DD4BF"), QColor("#0E8C86")};
	if (k == "mic" || k == "speaker" || k == "app" || k == "music" || k == "desk")
		return {QColor("#34D399"), QColor("#0F9D63")};
	if (k == "element")
		return {QColor("#FF6FB5"), QColor("#D02F86")};
	return {QColor("#7A8597"), QColor("#4A5363")};
}

// The pictogram, drawn white in a 24×24 box.
static void pictogram(QPainter &p, const QString &k)
{
	const QColor white(255, 255, 255);
	QPen pen(white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	auto rr = [&](QRectF r, qreal rad) { p.drawRoundedRect(r, rad, rad); };
	auto fill = [&] {
		p.setBrush(white);
	};
	auto noFill = [&] { p.setBrush(Qt::NoBrush); };
	auto waves = [&](QPointF c, int n, qreal start = 0) { // little signal arcs, up-right
		for (int i = 0; i < n; ++i) {
			const qreal r = 2.6 + i * 2.6 + start;
			p.drawArc(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), 0 * 16, 90 * 16);
		}
	};

	if (k == "camera" || k == "ipcam" || k == "ndi") {
		rr(QRectF(3.5, 8, 12, 9), 2.2);
		QPainterPath tri;
		tri.moveTo(15.5, 11);
		tri.lineTo(20.5, 8.5);
		tri.lineTo(20.5, 16.5);
		tri.lineTo(15.5, 14);
		tri.closeSubpath();
		fill();
		p.drawPath(tri);
		noFill();
		if (k == "camera") {
			p.drawEllipse(QPointF(9.5, 12.5), 2.2, 2.2);
		} else if (k == "ipcam") {
			waves(QPointF(4.5, 7), 2, 0.5);
		} else {
			p.save();
			QFont f;
			f.setPixelSize(5);
			f.setBold(true);
			p.setFont(f);
			p.drawText(QRectF(3.5, 8, 12, 9), Qt::AlignCenter, "NDI");
			p.restore();
		}
	} else if (k == "phone") {
		rr(QRectF(7.5, 3.5, 9, 17), 2.4);
		p.drawLine(QPointF(10.5, 6), QPointF(13.5, 6));
		fill();
		p.drawEllipse(QPointF(12, 17.6), 0.9, 0.9);
	} else if (k == "guest") {
		p.drawEllipse(QPointF(12, 8.5), 3.6, 3.6);
		QPainterPath body;
		body.moveTo(5, 20);
		body.cubicTo(5, 14.5, 19, 14.5, 19, 20);
		p.drawPath(body);
	} else if (k == "screen") {
		rr(QRectF(3.5, 4.5, 17, 11.5), 1.8);
		p.drawLine(QPointF(12, 16), QPointF(12, 19.5));
		p.drawLine(QPointF(8, 19.5), QPointF(16, 19.5));
	} else if (k == "window") {
		rr(QRectF(3.5, 5, 17, 14), 2);
		p.drawLine(QPointF(3.5, 9), QPointF(20.5, 9));
		fill();
		p.setPen(Qt::NoPen);
		p.drawEllipse(QPointF(6, 7), 0.8, 0.8);
		p.drawEllipse(QPointF(8.5, 7), 0.8, 0.8);
	} else if (k == "game") {
		QPainterPath pad;
		pad.addRoundedRect(QRectF(3, 7.5, 18, 10), 5, 5);
		p.drawPath(pad);
		p.drawLine(QPointF(8, 10.3), QPointF(8, 14.7));
		p.drawLine(QPointF(5.8, 12.5), QPointF(10.2, 12.5));
		fill();
		p.setPen(Qt::NoPen);
		p.drawEllipse(QPointF(15.5, 11.2), 1.1, 1.1);
		p.drawEllipse(QPointF(17.8, 13.6), 1.1, 1.1);
	} else if (k == "video") {
		rr(QRectF(3.5, 5, 17, 14), 2.5);
		QPainterPath tri;
		tri.moveTo(10, 8.8);
		tri.lineTo(15.6, 12);
		tri.lineTo(10, 15.2);
		tri.closeSubpath();
		fill();
		p.drawPath(tri);
	} else if (k == "stream") {
		fill();
		p.drawEllipse(QPointF(12, 12), 1.8, 1.8);
		noFill();
		for (int i = 0; i < 2; ++i) {
			const qreal r = 4.6 + i * 3.4;
			const QRectF a(12 - r, 12 - r, 2 * r, 2 * r);
			p.drawArc(a, -40 * 16, 80 * 16);
			p.drawArc(a, 140 * 16, 80 * 16);
		}
	} else if (k == "web") {
		p.drawEllipse(QPointF(12, 12), 8, 8);
		p.drawEllipse(QPointF(12, 12), 3.6, 8);
		p.drawLine(QPointF(4.2, 12), QPointF(19.8, 12));
	} else if (k == "photo" || k == "slides") {
		const QRectF r = k == "photo" ? QRectF(3.5, 5, 17, 14) : QRectF(5.5, 7, 15, 12.5);
		if (k == "slides") {
			p.drawLine(QPointF(3.5, 16.5), QPointF(3.5, 6.5));
			p.drawLine(QPointF(3.5, 5), QPointF(17, 5));
		}
		rr(r, 2.2);
		QPainterPath m;
		m.moveTo(r.left() + 1.5, r.bottom() - 1.5);
		m.lineTo(r.left() + r.width() * 0.4, r.top() + r.height() * 0.45);
		m.lineTo(r.left() + r.width() * 0.62, r.top() + r.height() * 0.7);
		m.lineTo(r.left() + r.width() * 0.75, r.top() + r.height() * 0.55);
		m.lineTo(r.right() - 1.5, r.bottom() - 1.5);
		p.drawPath(m);
		fill();
		p.drawEllipse(QPointF(r.right() - 4, r.top() + 3.8), 1.2, 1.2);
	} else if (k == "text") {
		QPen bold(white, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
		p.setPen(bold);
		p.drawLine(QPointF(6, 6.5), QPointF(18, 6.5));
		p.drawLine(QPointF(12, 6.5), QPointF(12, 18.5));
		p.setPen(pen);
		p.drawLine(QPointF(9.5, 18.5), QPointF(14.5, 18.5));
	} else if (k == "color") {
		QPainterPath drop;
		drop.moveTo(12, 3.8);
		drop.cubicTo(16, 9, 18, 11.5, 18, 14.2);
		drop.cubicTo(18, 17.8, 15.3, 20.2, 12, 20.2);
		drop.cubicTo(8.7, 20.2, 6, 17.8, 6, 14.2);
		drop.cubicTo(6, 11.5, 8, 9, 12, 3.8);
		p.drawPath(drop);
	} else if (k == "mic") {
		rr(QRectF(9, 3.5, 6, 10.5), 3);
		p.drawArc(QRectF(6, 7.5, 12, 10), 200 * 16, 140 * 16);
		p.drawLine(QPointF(12, 17.6), QPointF(12, 20.5));
		p.drawLine(QPointF(9, 20.5), QPointF(15, 20.5));
	} else if (k == "speaker" || k == "app") {
		QPainterPath s;
		s.moveTo(4, 9.5);
		s.lineTo(7.5, 9.5);
		s.lineTo(12, 5.5);
		s.lineTo(12, 18.5);
		s.lineTo(7.5, 14.5);
		s.lineTo(4, 14.5);
		s.closeSubpath();
		fill();
		p.drawPath(s);
		noFill();
		if (k == "speaker") {
			p.drawArc(QRectF(10.5, 8.5, 7, 7), -55 * 16, 110 * 16);
			p.drawArc(QRectF(9, 5.5, 12, 13), -55 * 16, 110 * 16);
		} else {
			rr(QRectF(14.5, 6.5, 6.5, 6.5), 1.4);
			p.drawLine(QPointF(15.5, 15.5), QPointF(20, 15.5));
			p.drawLine(QPointF(15.5, 18), QPointF(18.5, 18));
		}
	} else if (k == "music") {
		p.drawLine(QPointF(10, 17), QPointF(10, 5));
		p.drawLine(QPointF(10, 5), QPointF(18, 3.8));
		p.drawLine(QPointF(18, 3.8), QPointF(18, 15.5));
		fill();
		p.drawEllipse(QPointF(7.6, 17.2), 2.6, 2.1);
		p.drawEllipse(QPointF(15.6, 15.7), 2.6, 2.1);
	} else if (k == "desk") {
		for (int i = 0; i < 3; ++i) {
			const qreal x = 6.5 + i * 5.5;
			p.drawLine(QPointF(x, 4), QPointF(x, 20));
			const qreal y = i == 0 ? 14 : i == 1 ? 8 : 12;
			fill();
			rr(QRectF(x - 2.2, y - 1.4, 4.4, 2.8), 0.8);
			noFill();
		}
	} else if (k == "scene") {
		rr(QRectF(7.5, 3.5, 13, 10), 1.8);
		p.save();
		p.setBrush(QColor(255, 255, 255, 60));
		rr(QRectF(3.5, 9.5, 13, 10), 1.8);
		p.restore();
	} else if (k == "element") {
		auto star = [&](QPointF c, qreal r) {
			QPainterPath s;
			s.moveTo(c.x(), c.y() - r);
			s.quadTo(c.x() + r * 0.15, c.y() - r * 0.15, c.x() + r, c.y());
			s.quadTo(c.x() + r * 0.15, c.y() + r * 0.15, c.x(), c.y() + r);
			s.quadTo(c.x() - r * 0.15, c.y() + r * 0.15, c.x() - r, c.y());
			s.quadTo(c.x() - r * 0.15, c.y() - r * 0.15, c.x(), c.y() - r);
			p.drawPath(s);
		};
		fill();
		p.setPen(Qt::NoPen);
		star(QPointF(10.5, 13.5), 7.5);
		star(QPointF(18, 6), 3.2);
	} else {
		p.drawEllipse(QPointF(12, 12), 7, 7);
		fill();
		p.drawEllipse(QPointF(12, 12), 2.6, 2.6);
	}
}

QPixmap pixmap(const QString &k, int size, qreal dpr, const QColor &own)
{
	static QHash<QString, QPixmap> cache;
	const QString id = QString("%1|%2|%3|%4").arg(k).arg(size).arg(dpr).arg(own.isValid() ? own.name() : QString());
	if (cache.contains(id))
		return cache.value(id);

	QPixmap pm(qCeil(size * dpr), qCeil(size * dpr));
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	const QRectF tile(0.5, 0.5, size - 1, size - 1);
	const qreal rad = size * 0.27;
	if (k == "color" && own.isValid()) {
		// A colour source shows its own colour.
		p.setPen(QPen(QColor(255, 255, 255, 140), 1));
		p.setBrush(own);
		p.drawRoundedRect(tile, rad, rad);
	} else {
		const auto [top, bottom] = family(k);
		QLinearGradient g(tile.topLeft(), tile.bottomLeft());
		g.setColorAt(0, top);
		g.setColorAt(1, bottom);
		p.setPen(QPen(QColor(255, 255, 255, 38), 1));
		p.setBrush(g);
		p.drawRoundedRect(tile, rad, rad);
	}
	// The pictogram in the middle 72% of the tile, drawn on its own layer so
	// it can turn dark on a light colour swatch.
	QPixmap layer(pm.size());
	layer.setDevicePixelRatio(dpr);
	layer.fill(Qt::transparent);
	{
		QPainter d(&layer);
		d.setRenderHint(QPainter::Antialiasing);
		const qreal box = size * 0.72;
		d.translate((size - box) / 2, (size - box) / 2);
		d.scale(box / 24.0, box / 24.0);
		pictogram(d, k);
		if (k == "color" && own.isValid() && own.lightnessF() > 0.7) {
			d.resetTransform();
			d.setCompositionMode(QPainter::CompositionMode_SourceIn);
			d.fillRect(QRectF(0, 0, size, size), QColor(20, 24, 32, 200));
		}
	}
	p.drawPixmap(0, 0, layer);
	p.end();
	cache.insert(id, pm);
	return pm;
}

QPixmap pixmap(obs_source_t *src, int size, qreal dpr)
{
	return pixmap(key(src), size, dpr, swatch(src));
}

QIcon icon(const QString &k, int size)
{
	QIcon i;
	i.addPixmap(pixmap(k, size, 1.0));
	i.addPixmap(pixmap(k, size, 2.0));
	return i;
}

QIcon icon(obs_source_t *src, int size)
{
	QIcon i;
	i.addPixmap(pixmap(src, size, 1.0));
	i.addPixmap(pixmap(src, size, 2.0));
	return i;
}

void sheet(const QString &path)
{
	const QStringList keys = {"camera", "ipcam", "ndi", "phone", "guest", "screen", "window", "game",
				  "video", "stream", "web", "photo", "slides", "text", "color", "mic",
				  "speaker", "app", "music", "desk", "scene", "element", "source"};
	const int cell = 110, cols = 8;
	QImage img(cols * cell * 2, ((keys.size() + cols - 1) / cols) * 90 * 2, QImage::Format_ARGB32_Premultiplied);
	img.setDevicePixelRatio(2);
	img.fill(QColor("#101318"));
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QColor(255, 255, 255, 200));
	QFont f;
	f.setPixelSize(12);
	p.setFont(f);
	for (int i = 0; i < keys.size(); ++i) {
		const int x = (i % cols) * cell, y = (i / cols) * 90;
		const QColor own = keys[i] == "color" ? QColor("#FFD43B") : QColor();
		p.drawPixmap(x + (cell - 44) / 2, y + 12, pixmap(keys[i], 44, 2.0, own));
		p.drawText(QRect(x, y + 60, cell, 20), Qt::AlignCenter, keys[i]);
	}
	p.end();
	img.save(path);
}

} // namespace srcicon
