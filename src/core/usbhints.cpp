#include "usbhints.h"
#include "platform.h"
#include "ui/i18n.h"
#include <QVector>

namespace usbhints {

namespace {
struct Brand {
	quint16 vendor;
	const char *name;
	enum Kind { Camera, Apple, Android, Capture } kind;
};

// USB vendor numbers (usb.ids) of cameras, phones and capture boxes.
const Brand kBrands[] = {
	{0x054c, "Sony", Brand::Camera},	  {0x04a9, "Canon", Brand::Camera},
	{0x04b0, "Nikon", Brand::Camera},	  {0x04da, "Panasonic", Brand::Camera},
	{0x04cb, "Fujifilm", Brand::Camera},	  {0x2672, "GoPro", Brand::Camera},
	{0x2ca3, "DJI", Brand::Camera},	  {0x2e1a, "Insta360", Brand::Camera},
	{0x07b4, "OM System", Brand::Camera},	  {0x1edb, "Blackmagic", Brand::Capture},
	{0x0fd9, "Elgato", Brand::Capture},	  {0x05ac, "Apple", Brand::Apple},
	{0x04e8, "Samsung", Brand::Android},	  {0x18d1, "Google", Brand::Android},
	{0x2717, "Xiaomi", Brand::Android},	  {0x12d1, "Huawei", Brand::Android},
	{0x22d9, "Oppo", Brand::Android},	  {0x2d95, "Vivo", Brand::Android},
	{0x2a45, "Tecno / Infinix", Brand::Android}, {0x1004, "LG", Brand::Android},
	{0x0bb4, "HTC", Brand::Android},	  {0x2a70, "OnePlus", Brand::Android},
	{0x0e8d, "Android", Brand::Android},	  {0x19d2, "ZTE", Brand::Android},
	{0x1949, "Amazon", Brand::Android},	  {0x22b8, "Motorola", Brand::Android},
};

QString cameraAdvice(const QString &brand)
{
	if (brand == "Sony")
		return T("Sur la caméra : Menu › Réseau (ou Réglages) › Connexion USB › « Streaming USB » (ou « Diffusion USB »), "
			 "puis débranchez et rebranchez le câble. Modèles plus anciens : installez « Imaging Edge Webcam » (gratuit, Sony).");
	if (brand == "Canon")
		return T("Installez « EOS Webcam Utility » (gratuit, Canon) et relancez StudioSpace ; sur les modèles récents, "
			 "choisissez aussi le mode « UVC » dans le menu de la caméra.");
	if (brand == "Nikon")
		return T("Sur les Z récents : Menu réseau › Connexion USB › « UVC/UAC ». Sinon installez « Nikon Webcam Utility » (gratuit).");
	if (brand == "Panasonic")
		return T("Sur la caméra : Menu › Connexion USB › « Streaming USB » (ou « Webcam »). Sinon installez « LUMIX Webcam Software ».");
	if (brand == "Fujifilm")
		return T("Sur la caméra : Mode connexion › « Webcam USB ». Sinon installez « FUJIFILM X Webcam » (gratuit).");
	if (brand == "GoPro")
		return T("Sur la GoPro : Préférences › Connexions › Connexion USB › « GoPro Connect », ou installez l'appli GoPro Webcam.");
	if (brand == "DJI" || brand == "Insta360")
		return T("Quand l'écran de la caméra demande le mode USB, choisissez « Webcam » (ou « UVC »).");
	return T("Dans le menu de la caméra, cherchez « Streaming USB », « Webcam » ou « UVC », puis rebranchez le câble.");
}
} // namespace

QVector<Hint> forPlugged(const QStringList &cameraNames)
{
	auto shown = [&](const QString &word) {
		if (word.trimmed().size() < 3)
			return false;
		for (const QString &c : cameraNames)
			if (c.contains(word, Qt::CaseInsensitive) || word.contains(c, Qt::CaseInsensitive))
				return true;
		return false;
	};
	QVector<Hint> out;
	QStringList seen;
	for (const platform::UsbDevice &d : platform::usbDevices()) {
		const Brand *b = nullptr;
		for (const Brand &x : kBrands)
			if (x.vendor == d.vendor)
				b = &x;
		if (!b)
			continue;
		const QString brand = QString::fromUtf8(b->name);
		QString product = d.product.trimmed();
		if (b->kind == Brand::Apple) {
			// Keyboards, mice, displays of Apple: only phones and tablets matter here.
			if (!product.contains("iPhone", Qt::CaseInsensitive) && !product.contains("iPad", Qt::CaseInsensitive))
				continue;
			if (shown("iPhone") || shown("iPad"))
				continue;
		} else if (shown(product) || (b->kind == Brand::Camera && shown(brand))) {
			continue; // already in the list as a camera
		}
		const QString device = product.isEmpty() || product.contains(brand, Qt::CaseInsensitive)
					       ? (product.isEmpty() ? brand : product)
					       : brand + " " + product;
		if (seen.contains(device))
			continue;
		seen << device;
		Hint h{device, {}};
		switch (b->kind) {
		case Brand::Camera:
			h.advice = T("Branchée, mais pas encore vue comme caméra. ") + cameraAdvice(brand)
				   + T(" Déjà fait ? Débranchez, rebranchez, puis « Rechercher à nouveau ».");
			break;
		case Brand::Capture:
			h.advice = T("Boîtier branché sans image : installez son pilote (Blackmagic Desktop Video, Elgato…), "
				     "vérifiez que la caméra est allumée et reliée en HDMI ou SDI, puis « Rechercher à nouveau ».");
			break;
		case Brand::Apple:
#ifdef __APPLE__
			h.advice = T("Déverrouillez-le et touchez « Se fier à cet ordinateur ». Son écran apparaît ici quelques secondes "
				     "après : ouvrez l'appareil photo de l'iPhone pour filmer. Pour la caméra seule, sans câble : "
				     "« Caméra téléphone » (QR code).");
#else
			h.advice = T("Windows ne reçoit pas l'image d'un iPhone par câble. Utilisez « Caméra téléphone » : "
				     "scannez le QR code, l'iPhone filme en direct.");
#endif
			break;
		case Brand::Android:
			h.advice = T("Sur le téléphone, touchez la notification « USB » et choisissez « Webcam » (Android 14 et plus : "
				     "Pixel, Samsung récents…). Sinon utilisez « Caméra téléphone » : scannez le QR code.");
			break;
		}
		out << h;
	}
	return out;
}

QString whenNothing()
{
	return T("Aucune caméra ne répond. Vérifiez : le câble transporte bien les données (certains câbles USB-C ne font que "
		 "charger), la caméra est en mode « Streaming USB » / « Webcam », et aucun autre logiciel (OBS, Zoom, Teams) "
		 "ne l'utilise en même temps. Une caméra qui n'a qu'une sortie HDMI demande un boîtier de capture HDMI-USB.")
#ifdef _WIN32
	       + T(" Windows peut aussi bloquer la caméra : Paramètres › Confidentialité › Caméra › « Autoriser les "
		   "applications de bureau ».")
#endif
		;
}
}
