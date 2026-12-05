#include "scenedialogs.h"
#include "i18n.h"
#include "core/studio.h"
#include "sourcedisplay.h"
#include "theme.h"
#include <QButtonGroup>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <cmath>

static const char *kDialogStyle = R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QLineEdit, QComboBox { background: #0D1846; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 12px; font-weight: 700; font-size: 14px; }
QLabel#badgeOk { background: #22C55E; color: #070B24; border-radius: 10px; padding: 4px 10px; font-weight: 700; }
QLabel#badgeWarn { background: #FFD60A; color: #070B24; border-radius: 10px; padding: 4px 10px; font-weight: 700; }
QLabel#value { color: #7EA6FF; font-weight: 600; }
)";

static QLabel *lbl(const QString &t, const char *name)
{
	auto *l = new QLabel(t);
	l->setObjectName(name);
	return l;
}

// --------------------------------------------------------------------------
ViewEditor::ViewEditor(Studio *studio, int shot, QWidget *parent) : QDialog(parent), m_studio(studio), m_shot(shot)
{
	const Shot &s = studio->shots()[shot];
	setWindowTitle(T("Éditeur de vue"));
	setStyleSheet(theme::styleSheet() + kDialogStyle);
	resize(1180, 640);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	root->addWidget(lbl(T("Cadrer <b>") + s.name.toHtmlEscaped() + "</b>", "h1"));

	auto *cols = new QHBoxLayout;
	cols->setSpacing(16);
	auto *frame = new QFrame;
	frame->setObjectName("previewFrame");
	auto *fv = new QVBoxLayout(frame);
	fv->setContentsMargins(6, 6, 6, 6);
	auto *display = new SourceDisplay;
	display->setSource(studio->shotSource(shot));
	fv->addWidget(display);
	cols->addWidget(frame, 3);

	auto *side = new QFrame;
	side->setObjectName("panel");
	side->setFixedWidth(330);
	auto *sv = new QVBoxLayout(side);
	sv->setContentsMargins(18, 16, 18, 16);
	sv->setSpacing(10);
	sv->addWidget(lbl(T("ZOOM DANS L'IMAGE"), "eyebrow"));
	auto *explain = lbl(T("Le zoom se fait dans l'image, la caméra ne bouge pas. Tant que le badge est vert, "
			    "aucun pixel n'est inventé."), "muted");
	explain->setWordWrap(true);
	sv->addWidget(explain);

	auto *zr = new QHBoxLayout;
	m_zoom = new QSlider(Qt::Horizontal);
	m_zoom->setRange(100, 400);
	m_zoom->setValue(int(std::lround(s.layout.zoom * 100)));
	m_zoomLabel = lbl("", "value");
	m_zoomLabel->setMinimumWidth(52);
	zr->addWidget(m_zoom, 1);
	zr->addWidget(m_zoomLabel);
	sv->addLayout(zr);
	m_badge = new QLabel;
	sv->addWidget(m_badge, 0, Qt::AlignLeft);

	sv->addSpacing(8);
	sv->addWidget(lbl(T("POSITION DU CADRE"), "eyebrow"));
	auto slider = [&](const QString &name, double v) {
		auto *row = new QHBoxLayout;
		auto *l = lbl(name, "muted");
		l->setMinimumWidth(80);
		row->addWidget(l);
		auto *sl = new QSlider(Qt::Horizontal);
		sl->setRange(0, 1000);
		sl->setValue(int(std::lround(v * 1000)));
		row->addWidget(sl, 1);
		sv->addLayout(row);
		return sl;
	};
	m_x = slider(T("Gauche ↔ droite"), s.layout.cx);
	m_y = slider(T("Haut ↕ bas"), s.layout.cy);

	auto *center = new QPushButton(T("Recentrer"));
	center->setObjectName("pill");
	connect(center, &QPushButton::clicked, this, [this] {
		m_x->setValue(500);
		m_y->setValue(500);
	});
	sv->addWidget(center, 0, Qt::AlignLeft);
	sv->addStretch();
	auto *done = new QPushButton(T("Terminé"));
	done->setObjectName("primary");
	connect(done, &QPushButton::clicked, this, &QDialog::accept);
	sv->addWidget(done);
	cols->addWidget(side);
	root->addLayout(cols, 1);

	for (QSlider *sl : {m_zoom, m_x, m_y})
		connect(sl, &QSlider::valueChanged, this, &ViewEditor::apply);
	refreshBadge();
}

void ViewEditor::apply()
{
	m_studio->setView(m_shot, m_zoom->value() / 100.0, m_x->value() / 1000.0, m_y->value() / 1000.0);
	refreshBadge();
}

void ViewEditor::refreshBadge()
{
	const double z = m_zoom->value() / 100.0;
	const double max = m_studio->losslessZoom(m_shot);
	m_zoomLabel->setText(QString("×%1").arg(z, 0, 'f', 2).replace('.', ','));
	const bool ok = z <= max + 1e-6;
	m_badge->setObjectName(ok ? "badgeOk" : "badgeWarn");
	m_badge->setText(ok ? QString(T("Sans perte (jusqu'à ×%1)")).arg(max, 0, 'f', 1).replace('.', ',')
			    : QString(T("Au-delà de ×%1 : image moins nette")).arg(max, 0, 'f', 1).replace('.', ','));
	m_badge->style()->unpolish(m_badge);
	m_badge->style()->polish(m_badge);
}

// --------------------------------------------------------------------------
// Little drawing of the layout, in charter colours.
static QPixmap sketch(const QString &kind)
{
	QPixmap pm(320, 180);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(theme::NightLight);
	p.drawRoundedRect(QRectF(0, 0, 320, 180), 14, 14);
	const QColor c[] = {theme::Blue, theme::Sky, theme::Green};
	auto box = [&](QRectF r, int i, const QString &n) {
		p.setBrush(c[i]);
		p.drawRoundedRect(r, 10, 10);
		p.setPen(i == 1 ? theme::Night : Qt::white);
		p.setFont(QFont("Sora", 16, QFont::Bold));
		p.drawText(r, Qt::AlignCenter, n);
		p.setPen(Qt::NoPen);
	};
	if (kind == "duo") {
		box({8, 8, 148, 164}, 0, "1");
		box({164, 8, 148, 164}, 1, "2");
	} else if (kind == "trio") {
		box({8, 8, 96, 164}, 0, "1");
		box({112, 8, 96, 164}, 1, "2");
		box({216, 8, 96, 164}, 2, "3");
	} else {
		box({8, 8, 304, 164}, 0, "1");
		box({200, 104, 100, 56}, 1, "2");
	}
	return pm;
}

ComposeDialog::ComposeDialog(Studio *studio, QWidget *parent) : QDialog(parent), m_studio(studio)
{
	setWindowTitle(T("Composer un plan"));
	setStyleSheet(theme::styleSheet() + kDialogStyle);
	resize(760, 520);
	for (const Shot &s : studio->shots())
		if (s.input && !m_inputs.contains(s.input))
			m_inputs.push_back(s.input);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	root->addWidget(lbl(T("Composer un <b>plan</b>"), "h1"));

	auto *kinds = new QHBoxLayout;
	auto *group = new QButtonGroup(this);
	const QVector<QPair<QString, QString>> list = {{"duo", T("Duo côte à côte")}, {"pip", T("Incrustation")},
						       {"trio", T("Trio")}};
	for (const auto &k : list) {
		auto *b = new QPushButton(k.second);
		b->setObjectName("pill");
		b->setCheckable(true);
		b->setChecked(k.first == m_kind);
		group->addButton(b);
		const QString id = k.first;
		connect(b, &QPushButton::clicked, this, [this, id] { setKind(id); });
		kinds->addWidget(b);
	}
	kinds->addStretch();
	root->addLayout(kinds);

	auto *cols = new QHBoxLayout;
	cols->setSpacing(18);
	m_sketch = new QLabel;
	cols->addWidget(m_sketch, 0, Qt::AlignTop);
	auto *form = new QVBoxLayout;
	form->setSpacing(8);
	for (int i = 0; i < 3; ++i) {
		auto *l = lbl(QString(T("Place %1")).arg(i + 1), "muted");
		auto *cb = new QComboBox;
		for (obs_source_t *in : m_inputs)
			cb->addItem(QString::fromUtf8(obs_source_get_name(in)));
		cb->setCurrentIndex(m_inputs.isEmpty() ? -1 : i % m_inputs.size());
		form->addWidget(l);
		form->addWidget(cb);
		m_slotLabels << l;
		m_slots << cb;
	}
	form->addWidget(lbl(T("Nom du plan"), "muted"));
	m_name = new QLineEdit;
	form->addWidget(m_name);
	form->addStretch();
	cols->addLayout(form, 1);
	root->addLayout(cols, 1);

	auto *createB = new QPushButton(T("Créer le plan"));
	createB->setObjectName("primary");
	createB->setEnabled(m_inputs.size() >= 1);
	connect(createB, &QPushButton::clicked, this, &ComposeDialog::create);
	root->addWidget(createB);
	setKind(m_kind);
}

void ComposeDialog::setKind(const QString &kind)
{
	m_kind = kind;
	const int n = Studio::slotsFor(kind);
	for (int i = 0; i < m_slots.size(); ++i) {
		m_slots[i]->setVisible(i < n);
		m_slotLabels[i]->setVisible(i < n);
	}
	m_slotLabels[0]->setText(kind == "pip" ? "Image principale" : "Place 1");
	m_slotLabels[1]->setText(kind == "pip" ? "Petite image (incrustée)" : "Place 2");
	m_sketch->setPixmap(sketch(kind));
}

void ComposeDialog::create()
{
	QVector<obs_source_t *> chosen;
	QStringList names;
	for (int i = 0; i < Studio::slotsFor(m_kind); ++i) {
		const int idx = m_slots[i]->currentIndex();
		if (idx >= 0 && idx < m_inputs.size()) {
			chosen << m_inputs[idx];
			names << m_slots[i]->currentText();
		}
	}
	if (chosen.isEmpty())
		return;
	const QString name = m_name->text().trimmed().isEmpty() ? names.join(" + ") : m_name->text().trimmed();
	const int idx = m_studio->addComposition(name, m_kind, chosen);
	if (idx >= 0)
		m_studio->setPreview(idx);
	accept();
}
