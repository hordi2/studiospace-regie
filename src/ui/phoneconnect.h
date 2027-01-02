#pragma once
#include "core/phonecam.h"
#include "i18n.h"
#include <QMenu>
#include <QMessageBox>
#include <QWidget>

// "Connecter l'iPhone" / "Libérer l'iPhone" for a phone camera (see core/phonecam.h).
inline void connectPhone(QWidget *parent, obs_source_t *src)
{
	if (phonecam::connect(src))
		return;
	QMessageBox::information(parent, T("iPhone introuvable"),
				 QString(T("Le Mac ne voit pas « %1 » pour l'instant.\n\n"
					   "Rapprochez l'iPhone du Mac, déverrouillez-le une fois, "
					   "vérifiez que le Wi-Fi et le Bluetooth sont allumés sur les deux, "
					   "puis cliquez à nouveau sur « Connecter l'iPhone ».\n"
					   "Par câble : branchez-le et choisissez « Faire confiance » sur l'iPhone."))
					 .arg(phonecam::name(src)));
}

// Lets the phone go, with its microphone when src is its camera.
inline void releasePhone(obs_source_t *src)
{
	phonecam::park(src);
	if (QByteArray(obs_source_get_unversioned_id(src)).contains("avcapture"))
		phonecam::forEachPhoneMic([](obs_source_t *m) { phonecam::park(m); });
}

// Adds the phone entries to a source menu; nothing for another camera.
inline void addPhoneActions(QMenu &menu, QWidget *parent, obs_source_t *src)
{
	if (!phonecam::isPhone(src))
		return;
	if (phonecam::isParked(src)) {
		QAction *a = menu.addAction(T("Connecter l'iPhone (il sert de caméra)"));
		QFont f = a->font();
		f.setBold(true);
		a->setFont(f);
		QObject::connect(a, &QAction::triggered, parent, [parent, src] { connectPhone(parent, src); });
	} else {
		menu.addAction(T("Libérer l'iPhone (il ne se reconnecte plus tout seul)"), parent, [src] { releasePhone(src); });
	}
}
