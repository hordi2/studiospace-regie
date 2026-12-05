#include "theme.h"
#include <QFontDatabase>

namespace theme {
void loadFonts()
{
	for (const char *f : {"Sora-Light", "Sora-Regular", "Sora-SemiBold", "Sora-Bold", "DMSans-Regular",
			      "DMSans-Medium", "DMSans-SemiBold", "DMSans-Bold"})
		QFontDatabase::addApplicationFont(QString(":/fonts/%1.ttf").arg(f));
}

QString styleSheet()
{
	return R"(
* { font-family: "DM Sans"; color: #FFFFFF; }
QMainWindow { background: #070B24; }
QToolTip { background: #0D1846; color: #FFFFFF; border: 1px solid #1A5BFF; padding: 4px 8px; }

/* Top bar */
QWidget#topbar { background: #1A5BFF; border-radius: 18px; }
QLabel#chip { background: rgba(255,255,255,0.16); border-radius: 15px; padding: 5px 14px; font-weight: 600; }
QPushButton#modeChip { background: #FFFFFF; color: #1A5BFF; border: none; border-radius: 12px; padding: 5px 16px; font-weight: 700; }
#recChip { background: #070B24; border: none; border-radius: 12px; padding: 5px 14px; font-weight: 700; color: white; }
#liveChip { background: #FF3D57; border: none; border-radius: 12px; padding: 5px 14px; font-weight: 700; color: white; }
#liveChip[off="true"], #recChip[off="true"] { background: rgba(7,11,36,0.45); color: rgba(255,255,255,0.7); }

/* Panels */
QFrame#panel { background: #0D1846; border-radius: 18px; }
QLabel#eyebrow { color: #8A95C9; font-size: 11px; font-weight: 700; letter-spacing: 2px; }
QLabel#muted { color: #8A95C9; font-size: 12px; }
QLabel#title { font-family: "Sora"; font-size: 16px; font-weight: 600; }

/* Program / preview frames */
QFrame#programFrame { border: 3px solid #FF3D57; border-radius: 18px; background: #000000; }
QFrame#previewFrame { border: 3px solid #22C55E; border-radius: 18px; background: #000000; }
QLabel#programBadge { background: #FF3D57; border-radius: 10px; padding: 3px 12px; font-weight: 700; font-size: 12px; }
QLabel#previewBadge { background: #22C55E; color: #070B24; border-radius: 10px; padding: 3px 12px; font-weight: 700; font-size: 12px; }
QLabel#shotName { font-family: "Sora"; font-size: 15px; font-weight: 700; }

/* Transition buttons */
QPushButton#cutButton { background: #FF3D57; border: none; border-radius: 14px; font-family: "Sora"; font-size: 20px; font-weight: 700; padding: 12px; }
QPushButton#cutButton:pressed { background: #E0233F; }
QPushButton#autoButton { background: #1A5BFF; border: none; border-radius: 14px; font-family: "Sora"; font-size: 20px; font-weight: 700; padding: 12px; }
QPushButton#autoButton:pressed { background: #0E46D6; }
QPushButton#pill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 15px; padding: 6px 14px; font-weight: 600; }
QPushButton#pill:checked { background: #1A5BFF; border-color: #1A5BFF; }
QPushButton#pill:disabled { color: rgba(255,255,255,0.35); border-color: rgba(126,166,255,0.18); }
QPushButton#gfxPill { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 13px; padding: 5px 10px; font-weight: 600; font-size: 12px; }
QPushButton#gfxPill:checked { background: #FF3D57; border-color: #FF3D57; }
QPushButton#gfxStep { background: #7EA6FF; color: #070B24; border: none; border-radius: 13px; padding: 6px 10px; font-weight: 700; font-size: 12px; }
QPushButton#topChip { background: rgba(255,255,255,0.16); border: none; border-radius: 15px; padding: 5px 14px; font-weight: 600; }
QPushButton#topChip:hover { background: rgba(255,255,255,0.28); }
QPushButton#marker { background: #7EA6FF; color: #070B24; border: none; border-radius: 14px; padding: 12px; font-weight: 700; font-size: 14px; }
QPushButton#markerAlt { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 12px; font-weight: 700; font-size: 14px; }

/* T-bar */
QSlider::groove:horizontal { height: 8px; border-radius: 4px; background: rgba(126,166,255,0.25); }
QSlider::sub-page:horizontal { background: #1A5BFF; border-radius: 4px; }
QSlider::handle:horizontal { background: #FFFFFF; width: 26px; height: 26px; margin: -9px 0; border-radius: 13px; }

/* Shot bar */
QFrame#tile { background: #0D1846; border: 3px solid transparent; border-radius: 14px; }
QFrame#tile[state="program"] { border-color: #FF3D57; }
QFrame#tile[state="preview"] { border-color: #22C55E; }
QLabel#tileNumber { background: rgba(7,11,36,0.75); border-radius: 9px; padding: 1px 7px; font-size: 11px; font-weight: 700; }
QPushButton#tab { background: transparent; border: 1px solid rgba(126,166,255,0.35); border-radius: 13px; padding: 4px 16px; min-height: 18px; font-weight: 600; }
QPushButton#tab:checked { background: #1A5BFF; border-color: #1A5BFF; }

QPushButton#addTile { background: transparent; border: 2px dashed rgba(126,166,255,0.45); border-radius: 14px; font-weight: 700; color: #7EA6FF; }
QPushButton#addTile:hover { border-color: #7EA6FF; background: rgba(26,91,255,0.12); }
QMenu { background: #0D1846; border: 1px solid #1A5BFF; padding: 6px; }
QMenu::item { padding: 6px 18px; border-radius: 8px; }
QMenu::item:selected { background: #1A5BFF; }

/* Toggle */
QCheckBox::indicator { width: 34px; height: 18px; border-radius: 9px; background: rgba(126,166,255,0.3); }
QCheckBox::indicator:checked { background: #7EA6FF; }
)";
}
}
