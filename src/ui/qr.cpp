#include "qr.h"
#include <QPainter>
#include "qrcodegen.hpp"

QImage qrImage(const QString &text, int pixels, bool onWhite)
{
	using qrcodegen::QrCode;
	const QrCode qr = QrCode::encodeText(text.toUtf8().constData(), QrCode::Ecc::MEDIUM);
	const int n = qr.getSize(), border = 2, total = n + 2 * border;
	QImage img(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
	img.fill(onWhite ? Qt::white : Qt::transparent);
	QPainter p(&img);
	p.setPen(Qt::NoPen);
	p.setBrush(onWhite ? QColor("#070B24") : Qt::white);
	const double m = double(pixels) / total;
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x)
			if (qr.getModule(x, y))
				p.drawRect(QRectF((x + border) * m, (y + border) * m, m + 0.5, m + 0.5));
	return img;
}
