#include "theme.h"
#include "core/appsettings.h"
#include <QFontDatabase>

namespace theme {
void loadFonts()
{
	for (const char *f : {"Sora-Light", "Sora-Regular", "Sora-SemiBold", "Sora-Bold", "DMSans-Regular",
			      "DMSans-Medium", "DMSans-SemiBold", "DMSans-Bold"})
		QFontDatabase::addApplicationFont(QString(":/fonts/%1.ttf").arg(f));
}

namespace {
QString g_variant;
struct Palette {
	const char *bg, *panel, *panel2, *capsule, *line, *outline, *muted, *chip;
};
const Palette kNoir{"#000000", "#0E0E11", "#17171C", "rgba(10,10,12,0.94)", "rgba(255,255,255,0.12)",
		    "rgba(255,255,255,0.62)", "#8E8E98", "rgba(255,255,255,0.08)"};
const Palette kBleu{"#070B24", "#0D1846", "#13205A", "rgba(10,17,52,0.95)", "rgba(126,166,255,0.22)",
		    "rgba(198,214,255,0.66)", "#8A95C9", "rgba(126,166,255,0.14)"};
const Palette &pal()
{
	return variant() == "bleu" ? kBleu : kNoir;
}
} // namespace

QString variant()
{
	if (g_variant.isEmpty())
		g_variant = appsettings::get("theme", "noir").toString() == "bleu" ? "bleu" : "noir";
	return g_variant;
}

void setVariant(const QString &name)
{
	g_variant = name == "bleu" ? "bleu" : "noir";
	appsettings::set("theme", g_variant);
	const Palette &p = pal();
	Night = QColor(p.bg);
	NightLight = QColor(p.panel);
	Muted = QColor(p.muted);
	Track = g_variant == "bleu" ? QColor(126, 166, 255, 46) : QColor(255, 255, 255, 34);
}

QString styleSheet()
{
	static bool init = false;
	if (!init) {
		init = true;
		setVariant(variant());
	}
	const Palette &p = pal();
	QString css = R"(
* { font-family: "DM Sans"; color: #FFFFFF; }
QMainWindow, QDialog { background: @BG; }
QToolTip { background: @PANEL2; color: #FFFFFF; border: 1px solid @OUTLINE; padding: 4px 8px; }

/* Floating capsules: thin light outline, as on a pro camera monitor */
QFrame#capsule { background: @CAPSULE; border: 1px solid @OUTLINE; border-radius: 16px; }
QFrame#sep { background: @LINE; min-width: 1px; max-width: 1px; }
QLabel#micro { color: @MUTED; font-size: 9px; font-weight: 700; letter-spacing: 1.5px; }
QLabel#value { font-size: 13px; font-weight: 600; }
QLabel#valueBig { font-family: "Sora"; font-size: 15px; font-weight: 600; }
QPushButton#cellBtn { background: transparent; border: none; padding: 0; font-size: 13px; font-weight: 600; text-align: left; }
QPushButton#cellBtn:hover { color: #7EA6FF; }
QPushButton#cellBtn:checked { color: #7EA6FF; }

/* Left rail */
QFrame#rail { background: @BG; border-right: 1px solid @LINE; }
QPushButton#railBtn { background: transparent; border: 1px solid transparent; border-radius: 12px; padding: 6px 2px;
	font-size: 8px; font-weight: 700; color: @MUTED; min-width: 56px; max-width: 56px; }
QPushButton#railBtn:hover { color: #FFFFFF; background: @CHIP; }
QPushButton#railBtn:checked { color: #FFFFFF; border-color: @OUTLINE; background: @CHIP; }
QLabel#railTitle { color: @MUTED; font-size: 8px; font-weight: 700; letter-spacing: 1px; }

/* Top bar chips (kept for older names) */
QLabel#chip { background: @CHIP; border-radius: 12px; padding: 4px 12px; font-weight: 600; }
QPushButton#modeChip { background: transparent; border: none; padding: 0; font-weight: 700; font-size: 13px; text-align: left; }
QPushButton#modeChip:hover { color: #7EA6FF; }
#recChip, #liveChip { border: none; border-radius: 11px; padding: 4px 12px; font-weight: 700; font-size: 12px; color: white; }
#recChip { background: #FF3D57; }
#liveChip { background: #FF3D57; }
#liveChip[off="true"], #recChip[off="true"] { background: @CHIP; color: rgba(255,255,255,0.75); }

/* Panels */
QFrame#panel { background: @PANEL; border: 1px solid @LINE; border-radius: 16px; }
QLabel#eyebrow { color: @MUTED; font-size: 10px; font-weight: 700; letter-spacing: 2px; }
QLabel#muted { color: @MUTED; font-size: 12px; }
QLabel#title { font-family: "Sora"; font-size: 16px; font-weight: 600; }

/* Program / preview: thin outlines and small tags */
QFrame#programFrame { border: 2px solid #FF3D57; border-radius: 14px; background: #000000; }
QFrame#previewFrame { border: 2px solid #22C55E; border-radius: 14px; background: #000000; }
QLabel#programBadge { background: #FF3D57; border-radius: 8px; padding: 2px 9px; font-weight: 700; font-size: 10px; letter-spacing: 1px; }
QLabel#camBadge { background: rgba(0,0,0,0.35); border: 1px solid rgba(255,255,255,0.14); border-radius: 8px; padding: 1px 7px; font-weight: 700; font-size: 10px; }
QLabel#previewBadge { background: #22C55E; color: #04210F; border-radius: 8px; padding: 2px 9px; font-weight: 700; font-size: 10px; letter-spacing: 1px; }
QLabel#infoTag { background: rgba(0,0,0,0.55); border: 1px solid rgba(255,255,255,0.35); border-radius: 8px; padding: 2px 8px; font-size: 10px; font-weight: 600; }
QLabel#shotName { font-family: "Sora"; font-size: 14px; font-weight: 700; }

/* Take buttons */
QPushButton#cutButton { background: #FF3D57; border: none; border-radius: 12px; font-family: "Sora"; font-size: 15px; font-weight: 700; padding: 10px 22px; letter-spacing: 1px; }
QPushButton#cutButton:pressed { background: #E0233F; }
QPushButton#autoButton { background: #1A5BFF; border: none; border-radius: 12px; font-family: "Sora"; font-size: 15px; font-weight: 700; padding: 10px 22px; letter-spacing: 1px; }
QPushButton#autoButton:pressed { background: #0E46D6; }
QPushButton#pill { background: transparent; border: 1px solid @OUTLINE; border-radius: 12px; padding: 5px 12px; font-weight: 600; }
QPushButton#pill:checked { background: #1A5BFF; border-color: #1A5BFF; }
QPushButton#pill:disabled { color: rgba(255,255,255,0.35); border-color: @LINE; }
QPushButton#gfxPill { background: @PANEL2; border: 1px solid @LINE; border-radius: 12px; padding: 7px 10px; font-weight: 600; font-size: 12px; text-align: left; }
QPushButton#gfxPill:checked { background: #FF3D57; border-color: #FF3D57; }
QPushButton#gfxStep { background: #7EA6FF; color: #070B24; border: none; border-radius: 12px; padding: 6px 10px; font-weight: 700; font-size: 12px; }
QPushButton#topChip { background: @CHIP; border: none; border-radius: 12px; padding: 4px 12px; font-weight: 600; }
QPushButton#topChip:hover { background: rgba(255,255,255,0.2); }
QPushButton#topChip:disabled { color: rgba(255,255,255,0.3); }
QPushButton#marker { background: transparent; color: #FFD60A; border: none; padding: 0; font-weight: 700; font-size: 13px; text-align: left; }
QPushButton#markerAlt { background: transparent; border: none; padding: 0; font-weight: 600; font-size: 13px; text-align: left; }
QPushButton#markerAlt:hover, QPushButton#marker:hover { color: #7EA6FF; }
QPushButton#wide { background: @PANEL2; border: 1px solid @LINE; border-radius: 12px; padding: 8px 12px; font-weight: 600; }
QPushButton#wide:hover { border-color: @OUTLINE; }

/* Sliders (T-bar, durations) */
QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: @LINE; }
QSlider::sub-page:horizontal { background: #FFFFFF; border-radius: 2px; }
QSlider::handle:horizontal { background: #FFFFFF; width: 22px; height: 16px; margin: -6px 0; border-radius: 8px; }

/* Shots */
QFrame#tile { background: @PANEL; border: 1px solid @LINE; border-radius: 12px; }
QFrame#tile[state="program"] { border: 2px solid #FF3D57; }
QFrame#tile[state="preview"] { border: 2px solid #22C55E; }
QLabel#tileNumber { background: rgba(0,0,0,0.6); border-radius: 8px; padding: 1px 7px; font-size: 10px; font-weight: 700; }
QPushButton#tab { background: transparent; border: 1px solid @LINE; border-radius: 11px; padding: 3px 12px; min-height: 16px; font-weight: 600; font-size: 12px; }
QPushButton#tab:checked { background: #FFFFFF; color: #000000; border-color: #FFFFFF; }

QPushButton#addTile { background: transparent; border: 1px dashed @OUTLINE; border-radius: 12px; font-weight: 700; color: @MUTED; }
QPushButton#addTile:hover { color: #FFFFFF; background: @CHIP; }
QMenu { background: @PANEL2; border: 1px solid @OUTLINE; padding: 6px; border-radius: 10px; }
QMenu::item { padding: 6px 18px; border-radius: 8px; }
QMenu::item:selected { background: #1A5BFF; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }

/* Toggle */
QCheckBox::indicator { width: 32px; height: 18px; border-radius: 9px; background: @LINE; }
QCheckBox::indicator:checked { background: #22C55E; }
)";
	css.replace("@BG", p.bg).replace("@PANEL2", p.panel2).replace("@PANEL", p.panel).replace("@CAPSULE", p.capsule)
		.replace("@LINE", p.line).replace("@OUTLINE", p.outline).replace("@MUTED", p.muted).replace("@CHIP", p.chip);
	return css;
}
}
