#include "subjectdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/engine.h"
#include "core/studio.h"
#include "core/subjecttrack.h"
#include <obs.h>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

static QLabel *slbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	l->setWordWrap(true);
	return l;
}

SubjectPicture::SubjectPicture(SubjectDialog *d) : m_dialog(d)
{
	setMinimumSize(520, 292);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	setCursor(Qt::PointingHandCursor);
}

void SubjectPicture::setFrame(const QImage &img)
{
	m_frame = img;
	update();
}

QRectF SubjectPicture::pictureRect() const
{
	const QSizeF src = m_frame.isNull() ? QSizeF(16, 9) : QSizeF(m_frame.size());
	const QSizeF fit = src.scaled(QSizeF(size()), Qt::KeepAspectRatio);
	return QRectF(QPointF((width() - fit.width()) / 2, (height() - fit.height()) / 2), fit);
}

QPointF SubjectPicture::toUnit(const QPointF &p) const
{
	const QRectF r = pictureRect();
	return {std::clamp((p.x() - r.left()) / r.width(), 0.0, 1.0), std::clamp((p.y() - r.top()) / r.height(), 0.0, 1.0)};
}

QRectF SubjectPicture::toWidget(const QRectF &u) const
{
	const QRectF r = pictureRect();
	return {r.left() + u.x() * r.width(), r.top() + u.y() * r.height(), u.width() * r.width(), u.height() * r.height()};
}

void SubjectPicture::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const QRectF r = pictureRect();
	QPainterPath clip;
	clip.addRoundedRect(r, 14, 14);
	p.setClipPath(clip);
	if (m_frame.isNull()) {
		p.fillRect(r, QColor(255, 255, 255, 12));
		p.setPen(theme::Muted);
		p.drawText(r, Qt::AlignCenter, T("Créez d'abord un plan « Suivi »"));
		return;
	}
	p.drawImage(r, m_frame);
	const QString shot = m_dialog->current();
	const SubjectTracker::Follow f = m_dialog->m_tracker->follow(shot);
	// Outside the stage zone: darker, never followed.
	QRectF zone = f.zone;
	if (m_dragFrom.x() >= 0)
		zone = QRectF(toUnit(m_dragFrom), toUnit(m_dragTo)).normalized();
	if (!zone.isEmpty()) {
		QPainterPath shade;
		shade.addRect(r);
		shade.addRect(toWidget(zone));
		shade.setFillRule(Qt::OddEvenFill);
		p.fillPath(shade, QColor(0, 0, 0, 120));
		p.setPen(QPen(QColor("#FFD60A"), 2, Qt::DashLine));
		p.setBrush(Qt::NoBrush);
		p.drawRect(toWidget(zone));
	}
	p.setClipping(false);
	// Every face: orange; the person followed: green, with the frame on air.
	const QColor orange("#FF9F43"), green("#22C55E");
	for (const QRectF &fc : m_dialog->m_faces) {
		const bool chosen = f.locked && std::hypot(fc.center().x() - f.at.x(), fc.center().y() - f.at.y()) < std::max(0.05, f.faceH);
		p.setPen(QPen(chosen ? green : orange, chosen ? 3 : 2));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(toWidget(fc), 6, 6);
	}
	if (f.locked) {
		p.setPen(QPen(Qt::white, 2));
		p.drawRoundedRect(toWidget(m_dialog->m_tracker->frameFor(f)), 8, 8);
		QFont ft = font();
		ft.setBold(true);
		ft.setPixelSize(13);
		p.setFont(ft);
		const QRectF fr = toWidget(m_dialog->m_tracker->frameFor(f));
		p.fillRect(QRectF(fr.left(), fr.top() - 22, 132, 20), green);
		p.setPen(Qt::black);
		p.drawText(QRectF(fr.left() + 6, fr.top() - 22, 126, 20), Qt::AlignVCenter,
			   f.hold ? T("● Plan maintenu") : T("● Personne suivie"));
	}
}

void SubjectPicture::mousePressEvent(QMouseEvent *e)
{
	if (m_dialog->m_drawZone) {
		m_dragFrom = m_dragTo = e->position();
		return;
	}
	// A click on a face chooses that person.
	const QPointF u = toUnit(e->position());
	for (int i = 0; i < m_dialog->m_faces.size(); ++i)
		if (m_dialog->m_faces[i].adjusted(-0.02, -0.02, 0.02, 0.06).contains(u)) {
			m_dialog->lockFace(i);
			return;
		}
}

void SubjectPicture::mouseMoveEvent(QMouseEvent *e)
{
	if (m_dragFrom.x() >= 0) {
		m_dragTo = e->position();
		update();
	}
}

void SubjectPicture::mouseReleaseEvent(QMouseEvent *e)
{
	if (m_dragFrom.x() < 0)
		return;
	const QRectF z = QRectF(toUnit(m_dragFrom), toUnit(e->position())).normalized();
	m_dragFrom = QPointF(-1, -1);
	if (z.width() > 0.05 && z.height() > 0.05)
		m_dialog->setZone(z);
	m_dialog->m_drawZone = false;
	m_dialog->refreshControls();
}

// ---------------------------------------------------------------------------

SubjectDialog::SubjectDialog(Studio *studio, Engine *engine, SubjectTracker *tracker, QWidget *parent)
	: QDialog(parent), m_studio(studio), m_engine(engine), m_tracker(tracker)
{
	setWindowTitle(T("Suivre une personne"));
	setStyleSheet(theme::styleSheet() + QString(R"(
QDialog { background: %1; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QComboBox { background: %2; color: white; border: 1px solid rgba(255,255,255,0.28); border-radius: 10px; padding: 5px 10px; }
QComboBox QAbstractItemView { background: %2; color: white; selection-background-color: #1A5BFF; }
QPushButton#pillPrimary { background: #1A5BFF; border: none; border-radius: 15px; padding: 8px 16px; font-weight: 700; color: #fff; }
QPushButton#pillPrimary:checked { background: #F2B400; color: #000; }
QPushButton#pillPrimary:disabled { background: #142060; color: #4A5590; }
)").arg(theme::Night.name(), theme::NightLight.name()));
	resize(1180, 680);
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(22, 20, 22, 18);
	v->setSpacing(12);
	auto *top = new QHBoxLayout;
	top->addWidget(slbl(T("Suivre une <b>personne</b>"), "h1"), 1);
	top->addWidget(slbl(T("PLAN"), "micro"));
	m_shot = new QComboBox;
	m_shot->setMinimumWidth(260);
	top->addWidget(m_shot);
	auto *active = new QPushButton;
	active->setObjectName("pill");
	active->setCheckable(true);
	auto showActive = [active](bool on) {
		active->setChecked(on);
		active->setText(on ? T("● Suivi actif") : T("Suivi arrêté"));
	};
	showActive(m_tracker->enabled());
	connect(active, &QPushButton::toggled, m_tracker, &SubjectTracker::setEnabled);
	connect(m_tracker, &SubjectTracker::enabledChanged, active, showActive);
	top->addWidget(active);
	auto *make = new QPushButton(T("＋ Nouveau plan Suivi"));
	make->setObjectName("pill");
	top->addWidget(make);
	v->addLayout(top);
	v->addWidget(slbl(T("Une caméra fixe filme toute l'estrade ; le plan « Suivi » découpe la personne choisie et la suit quand elle marche, comme un caméraman. Cliquez sur la personne à suivre (cadre vert)."), "muted"));

	auto *body = new QHBoxLayout;
	body->setSpacing(18);
	m_picture = new SubjectPicture(this);
	body->addWidget(m_picture, 3);
	auto *side = new QVBoxLayout;
	side->setSpacing(10);
	m_state = slbl(QString(), "muted");
	side->addWidget(m_state);
	m_unlock = new QPushButton(T("Déverrouiller la personne"));
	m_unlock->setObjectName("pill");
	side->addWidget(m_unlock);
	side->addSpacing(6);
	side->addWidget(slbl(T("CADRAGE"), "micro"));
	m_framing = new QComboBox;
	for (int i = 0; i < 3; ++i)
		m_framing->addItem(SubjectTracker::framingLabel(i));
	side->addWidget(m_framing);
	side->addWidget(slbl(T("SEUIL DE MOUVEMENT"), "micro"));
	m_threshold = new QComboBox;
	for (int i = 0; i < 3; ++i)
		m_threshold->addItem(SubjectTracker::thresholdLabel(i));
	side->addWidget(m_threshold);
	side->addWidget(slbl(T("ZONE DE LA SCÈNE"), "micro"));
	auto *zr = new QHBoxLayout;
	m_zone = new QPushButton(T("Dessiner la zone"));
	m_zone->setObjectName("pill");
	m_clearZone = new QPushButton(T("Effacer"));
	m_clearZone->setObjectName("pill");
	zr->addWidget(m_zone, 1);
	zr->addWidget(m_clearZone);
	side->addLayout(zr);
	side->addWidget(slbl(T("Seules les personnes dans la zone sont suivies : le public est ignoré."), "muted"));
	side->addSpacing(6);
	m_hold = new QPushButton;
	m_hold->setObjectName("pillPrimary");
	m_hold->setCheckable(true);
	side->addWidget(m_hold);
	side->addStretch();
	body->addLayout(side, 1);
	v->addLayout(body, 1);
	auto *bottom = new QHBoxLayout;
	bottom->addWidget(slbl(T("Astuce : une caméra 4K garde une image nette même quand le plan Suivi zoome."), "muted"), 1);
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	bottom->addWidget(close);
	v->addLayout(bottom);

	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(make, &QPushButton::clicked, this, [this] {
		// The camera: the preview's input when it is a whole camera, else the first shot.
		const auto &s = m_studio->shots();
		int cam = m_studio->preview();
		if (cam < 0 || cam >= s.size() || s[cam].layout.zoom > 1.01 || m_tracker->isFollowShot(s[cam].name))
			cam = 0;
		const int i = m_tracker->createShot(cam);
		refreshShots();
		if (i >= 0)
			selectShot(i);
	});
	connect(m_shot, &QComboBox::currentIndexChanged, this, [this] { refreshFrame(); refreshControls(); });
	connect(m_unlock, &QPushButton::clicked, this, [this] { m_tracker->unlock(current()); refreshControls(); });
	connect(m_framing, &QComboBox::currentIndexChanged, this, [this](int i) {
		auto f = m_tracker->follow(current());
		f.framing = i;
		m_tracker->setFollow(current(), f);
	});
	connect(m_threshold, &QComboBox::currentIndexChanged, this, [this](int i) {
		auto f = m_tracker->follow(current());
		f.threshold = i;
		m_tracker->setFollow(current(), f);
	});
	connect(m_zone, &QPushButton::clicked, this, [this] {
		m_drawZone = true;
		m_picture->setCursor(Qt::CrossCursor);
		refreshControls();
	});
	connect(m_clearZone, &QPushButton::clicked, this, [this] { setZone({}); });
	connect(m_hold, &QPushButton::toggled, this, [this](bool on) {
		if (m_tracker->follow(current()).hold != on)
			m_tracker->setHold(current(), on);
		refreshControls();
	});
	connect(m_tracker, &SubjectTracker::changed, this, [this] {
		if (m_shot->count() != m_tracker->shots().size())
			refreshShots();
	});
	m_timer = new QTimer(this);
	m_timer->setInterval(400);
	connect(m_timer, &QTimer::timeout, this, &SubjectDialog::refreshFrame);
	m_timer->start();
	refreshShots();
	refreshFrame();
	refreshControls();
}

void SubjectDialog::refreshShots()
{
	const QSignalBlocker b(m_shot);
	const QString keep = current();
	m_shot->clear();
	for (const Shot &s : m_studio->shots())
		if (m_tracker->isFollowShot(s.name))
			m_shot->addItem(s.name, s.name);
	const int k = m_shot->findData(keep);
	if (k >= 0)
		m_shot->setCurrentIndex(k);
}

void SubjectDialog::selectShot(int shot)
{
	const auto &s = m_studio->shots();
	if (shot < 0 || shot >= s.size())
		return;
	const int k = m_shot->findData(s[shot].name);
	if (k >= 0)
		m_shot->setCurrentIndex(k);
	refreshFrame();
	refreshControls();
}

QString SubjectDialog::current() const
{
	return m_shot->currentData().toString();
}

obs_source_t *SubjectDialog::camera() const
{
	for (const Shot &s : m_studio->shots())
		if (s.name == current())
			return s.input;
	return nullptr;
}

void SubjectDialog::refreshFrame()
{
	obs_source_t *cam = camera();
	if (!cam) {
		m_picture->setFrame({});
		m_faces.clear();
		return;
	}
	const uint32_t sw = obs_source_get_width(cam), sh = obs_source_get_height(cam);
	if (!sw || !sh)
		return;
	m_faces = m_tracker->faces(cam);
	m_picture->setFrame(m_engine->grabSource(cam, 960, std::max<uint32_t>(2, uint32_t(960.0 * sh / sw)), true));
	refreshControls();
}

void SubjectDialog::refreshControls()
{
	const bool has = !current().isEmpty();
	const auto f = m_tracker->follow(current());
	for (QWidget *w : {static_cast<QWidget *>(m_framing), static_cast<QWidget *>(m_threshold), static_cast<QWidget *>(m_zone),
			   static_cast<QWidget *>(m_hold)})
		w->setEnabled(has);
	m_unlock->setEnabled(has && f.locked);
	m_clearZone->setEnabled(has && !f.zone.isEmpty());
	{
		const QSignalBlocker b1(m_framing), b2(m_threshold), b3(m_hold);
		m_framing->setCurrentIndex(f.framing);
		m_threshold->setCurrentIndex(f.threshold);
		m_hold->setChecked(f.hold);
	}
	m_hold->setText(f.hold ? T("▶ Reprendre le suivi") : T("⏸ Maintenir le plan"));
	m_zone->setText(m_drawZone ? T("Glissez sur l'image…") : T("Dessiner la zone"));
	if (!has)
		m_state->setText(T("Aucun plan Suivi : créez-en un avec « ＋ Nouveau plan Suivi »."));
	else if (!f.locked)
		m_state->setText(QString(T("%1 visage(s) dans l'image. Cliquez sur la personne à suivre.")).arg(m_faces.size()));
	else
		m_state->setText(f.hold ? T("Le plan est maintenu : le cadre ne bouge plus.") : T("Personne choisie : le cadre la suit."));
	if (!m_drawZone)
		m_picture->setCursor(Qt::PointingHandCursor);
	m_picture->update();
}

bool SubjectDialog::lockFace(int i)
{
	if (current().isEmpty() || i < 0 || i >= m_faces.size())
		return false;
	m_tracker->lock(current(), m_faces[i]);
	refreshControls();
	return true;
}

void SubjectDialog::setZone(const QRectF &z)
{
	if (current().isEmpty())
		return;
	auto f = m_tracker->follow(current());
	f.zone = z;
	m_tracker->setFollow(current(), f);
	refreshControls();
}
