#include "facemarkdialog.h"
#include "core/facefind.h"
#include "i18n.h"
#include "theme.h"
#include "core/audiomixer.h"
#include "core/autodirector.h"
#include "core/engine.h"
#include "core/studio.h"
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

static QLabel *flbl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

// One colour per face, the same on the picture and in the list.
static QColor faceColour(int i)
{
	static const QColor c[] = {QColor("#7EA6FF"), QColor("#22C55E"), QColor("#FFD60A"), QColor("#FF7AB6"),
				   QColor("#B58CFF"), QColor("#FF9F43"), QColor("#2EE6D6"), QColor("#FFFFFF")};
	return c[i % 8];
}

static const struct {
	const char *label;
	double zoom;
} kTightness[] = {{"Large", 1.6}, {"Moyen", 2.0}, {"Serré", 2.6}};

// ---------------------------------------------------------------------------

FacePicture::FacePicture(FaceMarkDialog *d) : m_dialog(d)
{
	setMinimumSize(480, 270);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	setCursor(Qt::CrossCursor);
}

void FacePicture::setFrame(const QImage &img)
{
	m_frame = img;
	update();
}

QRectF FacePicture::pictureRect() const
{
	const QSizeF src = m_frame.isNull() ? QSizeF(16, 9) : QSizeF(m_frame.size());
	const QSizeF fit = src.scaled(QSizeF(size()), Qt::KeepAspectRatio);
	return QRectF(QPointF((width() - fit.width()) / 2, (height() - fit.height()) / 2), fit);
}

QRectF FacePicture::frameOf(const FaceMarkDialog::Mark &m) const
{
	// What the view shows: 1/zoom of the picture, kept inside it (as on air).
	const QRectF p = pictureRect();
	const double w = p.width() / m.zoom, h = p.height() / m.zoom;
	double x = p.left() + m.cx * p.width() - w / 2, y = p.top() + m.cy * p.height() - h / 2;
	x = std::clamp(x, p.left(), p.right() - w);
	y = std::clamp(y, p.top(), p.bottom() - h);
	return QRectF(x, y, w, h);
}

void FacePicture::paintEvent(QPaintEvent *)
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
		p.drawText(r, Qt::AlignCenter, T("Choisissez une caméra"));
	} else {
		p.drawImage(r, m_frame);
	}
	const auto &marks = m_dialog->m_marks;
	// Darken what no face frame covers, so the frames read at a glance.
	if (!marks.isEmpty()) {
		QPainterPath shade;
		shade.addRect(r);
		for (const auto &m : marks)
			shade.addRect(frameOf(m));
		shade.setFillRule(Qt::OddEvenFill);
		p.fillPath(shade, QColor(0, 0, 0, 90));
	}
	p.setClipping(false);
	QFont f = font();
	f.setBold(true);
	f.setPixelSize(13);
	p.setFont(f);
	for (int i = 0; i < marks.size(); ++i) {
		const auto &m = marks[i];
		const QRectF fr = frameOf(m);
		const QColor c = faceColour(i);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, i == m_dialog->m_selected ? 3 : 2));
		p.drawRoundedRect(fr, 8, 8);
		// Face point and its number.
		const QPointF pt(r.left() + m.cx * r.width(), r.top() + m.cy * r.height());
		p.setPen(QPen(Qt::black, 1.5));
		p.setBrush(c);
		p.drawEllipse(pt, 13, 13);
		p.setPen(Qt::black);
		p.drawText(QRectF(pt.x() - 13, pt.y() - 13, 26, 26), Qt::AlignCenter, QString::number(i + 1));
		// Name capsule at the top left of the frame.
		const QString tag = (m.voice.isEmpty() || m.voice == m.name) ? m.name : QString("%1 · 🎙 %2").arg(m.name, m.voice);
		const QFontMetrics fm(f);
		const QRectF cap(fr.left() + 8, fr.top() + 8, fm.horizontalAdvance(tag) + 20, 24);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 170));
		p.drawRoundedRect(cap, 12, 12);
		p.setPen(c);
		p.drawText(cap, Qt::AlignCenter, tag);
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 90), 1));
	p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 14, 14);
}

void FacePicture::mousePressEvent(QMouseEvent *e)
{
	const QRectF r = pictureRect();
	if (!r.contains(e->position()) || m_dialog->cameraShot() < 0)
		return;
	auto &marks = m_dialog->m_marks;
	const QPointF pos = e->position();
	// A click near a face point grabs it; elsewhere it adds a face.
	for (int i = int(marks.size()) - 1; i >= 0; --i) {
		const QPointF pt(r.left() + marks[i].cx * r.width(), r.top() + marks[i].cy * r.height());
		if (QLineF(pt, pos).length() < 22) {
			m_drag = i;
			m_dialog->m_selected = i;
			m_dialog->rebuildList();
			update();
			return;
		}
	}
	if (e->button() != Qt::LeftButton)
		return;
	m_dialog->addMark((pos.x() - r.left()) / r.width(), (pos.y() - r.top()) / r.height());
	m_drag = int(marks.size()) - 1;
}

void FacePicture::mouseMoveEvent(QMouseEvent *e)
{
	if (m_drag < 0 || m_drag >= m_dialog->m_marks.size())
		return;
	const QRectF r = pictureRect();
	auto &m = m_dialog->m_marks[m_drag];
	m.cx = std::clamp((e->position().x() - r.left()) / r.width(), 0.0, 1.0);
	m.cy = std::clamp((e->position().y() - r.top()) / r.height(), 0.0, 1.0);
	update();
}

void FacePicture::mouseReleaseEvent(QMouseEvent *) { m_drag = -1; }

// ---------------------------------------------------------------------------

FaceMarkDialog::FaceMarkDialog(Studio *studio, AutoDirector *director, AudioMixer *mixer, Engine *engine,
			       QWidget *parent)
	: QDialog(parent), m_studio(studio), m_director(director), m_mixer(mixer), m_engine(engine)
{
	setWindowTitle(T("Repérer les visages"));
	setStyleSheet(theme::styleSheet() + QString(R"(
QDialog { background: %1; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#faceRow { background: rgba(255,255,255,0.05); border: 1px solid rgba(255,255,255,0.14); border-radius: 14px; }
QFrame#faceRow[sel="true"] { border: 1px solid rgba(255,255,255,0.55); }
QLabel#dot { border-radius: 13px; color: black; font-weight: 800; qproperty-alignment: AlignCenter; }
QLineEdit { background: transparent; border: none; font-weight: 700; font-size: 14px; color: white; }
QComboBox { background: %2; color: white; border: 1px solid rgba(255,255,255,0.28); border-radius: 10px; padding: 5px 10px; }
QComboBox QAbstractItemView { background: %2; color: white; selection-background-color: #1A5BFF; }
)").arg(theme::Night.name(), theme::NightLight.name()));
	resize(1180, 680);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(12);

	auto *head = new QHBoxLayout;
	head->addWidget(flbl(T("Repérer les <b>visages</b>"), "h1"));
	head->addStretch();
	auto *autoFind = new QPushButton(T("✦  Trouver les visages"));
	autoFind->setObjectName("pill");
	autoFind->setCursor(Qt::PointingHandCursor);
	autoFind->setToolTip(T("Repère tout seul les visages de l'image : il reste à vérifier les micros."));
	connect(autoFind, &QPushButton::clicked, this, [this, autoFind] {
		const int n = findFaces();
		autoFind->setText(n > 0 ? QString(T("✦  %1 visage(s) trouvé(s)")).arg(n) : T("✦  Aucun nouveau visage"));
		QTimer::singleShot(2500, autoFind, [autoFind] { autoFind->setText(T("✦  Trouver les visages")); });
	});
	head->addWidget(autoFind);
	head->addSpacing(12);
	head->addWidget(flbl(T("CAMÉRA"), "eyebrow"));
	m_camera = new QComboBox;
	m_camera->setMinimumWidth(220);
	head->addWidget(m_camera);
	root->addLayout(head);
	auto *hint = flbl(T("Cliquez sur chaque visage dans l'image, puis choisissez son micro. Quand cette voix parle, "
			    "le réalisateur auto montre ce cadrage serré, découpé dans la même caméra. "
			    "Faites glisser un repère pour le déplacer."),
			  "muted");
	hint->setWordWrap(true);
	root->addWidget(hint);

	auto *body = new QHBoxLayout;
	body->setSpacing(16);
	m_picture = new FacePicture(this);
	body->addWidget(m_picture, 1);
	auto *side = new QVBoxLayout;
	side->setSpacing(8);
	side->addWidget(flbl(T("VISAGES"), "eyebrow"));
	auto *listHost = new QWidget;
	m_list = new QVBoxLayout(listHost);
	m_list->setContentsMargins(0, 0, 0, 0);
	m_list->setSpacing(8);
	auto *scroll = new QScrollArea;
	scroll->setWidget(listHost);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setStyleSheet("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }");
	scroll->setFixedWidth(360);
	side->addWidget(scroll, 1);
	body->addLayout(side);
	root->addLayout(body, 1);

	auto *foot = new QHBoxLayout;
	auto *note = flbl(T("Astuce : une caméra 4K garde une image nette même en cadrage serré."), "muted");
	foot->addWidget(note);
	foot->addStretch();
	auto *cancel = new QPushButton(T("Annuler"));
	cancel->setObjectName("pill");
	auto *ok = new QPushButton(T("Créer les plans"));
	ok->setObjectName("autoButton");
	ok->setMinimumWidth(170);
	foot->addWidget(cancel);
	foot->addWidget(ok);
	root->addLayout(foot);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(ok, &QPushButton::clicked, this, [this] {
		apply();
		accept();
	});

	// Cameras: shots that show one whole input (not a view cut out of it).
	const auto &shots = m_studio->shots();
	for (int i = 0; i < shots.size(); ++i)
		if (shots[i].input && shots[i].layout.kind == "single" && shots[i].layout.zoom <= 1.01)
			m_camera->addItem(QString("%1  ·  %2").arg(shots[i].name, shots[i].subtitle), i);
	// Start on the director's wide shot when it is a camera.
	const int wide = m_camera->findText(m_director->rules().wideShot, Qt::MatchStartsWith);
	if (wide >= 0)
		m_camera->setCurrentIndex(wide);
	connect(m_camera, &QComboBox::currentIndexChanged, this, [this] {
		loadMarks();
		grabFrame();
	});
	m_timer = new QTimer(this);
	m_timer->setInterval(400);
	connect(m_timer, &QTimer::timeout, this, &FaceMarkDialog::grabFrame);
	m_timer->start();
	loadMarks();
	grabFrame();
}

int FaceMarkDialog::cameraShot() const { return m_camera->count() ? m_camera->currentData().toInt() : -1; }

void FaceMarkDialog::setCamera(int shot)
{
	const int i = m_camera->findData(shot);
	if (i >= 0)
		m_camera->setCurrentIndex(i);
}

void FaceMarkDialog::grabFrame()
{
	const int cam = cameraShot();
	if (cam < 0 || cam >= m_studio->shots().size())
		return;
	obs_source_t *src = m_studio->shots()[cam].input;
	const double iw = obs_source_get_width(src), ih = obs_source_get_height(src);
	if (iw <= 0 || ih <= 0)
		return;
	const uint32_t w = 960, h = uint32_t(std::max(1.0, 960.0 * ih / iw));
	m_picture->setFrame(m_engine->grabSource(src, w, h, true));
}

void FaceMarkDialog::loadMarks()
{
	m_marks.clear();
	m_removed.clear();
	m_selected = -1;
	const int cam = cameraShot();
	if (cam >= 0) {
		// Faces made earlier: views of this camera that a voice calls.
		const auto &rules = m_director->rules();
		obs_source_t *input = m_studio->shots()[cam].input;
		for (const Shot &s : m_studio->shots()) {
			if (s.input != input || s.layout.kind != "single" || s.layout.zoom <= 1.01)
				continue;
			const QString voice = rules.voiceShot.key(s.name);
			if (voice.isEmpty())
				continue;
			m_marks.append({s.name, voice, s.layout.cx, s.layout.cy, s.layout.zoom, s.name});
		}
	}
	rebuildList();
	m_picture->update();
}

int FaceMarkDialog::findFaces()
{
	grabFrame();
	const QVector<QRectF> found = facefind::faces(m_picture->frame());
	int added = 0;
	for (const QRectF &f : found) {
		const QPointF c = f.center();
		bool known = false;
		for (const Mark &m : m_marks)
			if (std::abs(m.cx - c.x()) < std::max(0.06, f.width()) && std::abs(m.cy - c.y()) < std::max(0.1, f.height()))
				known = true;
		if (known)
			continue;
		addMark(c.x(), c.y());
		// Tightness from the face's size: about a quarter of the cut-out's width.
		const double want = 0.25 / std::max(0.02, f.width());
		const double steps[3] = {1.6, 2.0, 2.6};
		double best = steps[0];
		for (double z : steps)
			if (std::abs(z - want) < std::abs(best - want))
				best = z;
		m_marks.last().zoom = best;
		++added;
	}
	rebuildList();
	m_picture->update();
	return added;
}

void FaceMarkDialog::addMark(double cx, double cy, const QString &voice)
{
	Mark m;
	m.cx = std::clamp(cx, 0.0, 1.0);
	m.cy = std::clamp(cy, 0.0, 1.0);
	// The next microphone nobody has yet, and its name for the face.
	QStringList taken;
	for (const Mark &o : m_marks)
		taken << o.voice;
	m.voice = voice;
	if (m.voice.isEmpty())
		for (const AudioMixer::Strip &s : m_mixer->strips())
			if (s.kind != T("Suit l'image") && !taken.contains(s.name)) {
				m.voice = s.name;
				break;
			}
	m.name = m.voice.isEmpty() ? QString(T("Visage %1")).arg(m_marks.size() + 1) : m.voice;
	m_marks.append(m);
	m_selected = int(m_marks.size()) - 1;
	rebuildList();
	m_picture->update();
}

void FaceMarkDialog::rebuildList()
{
	while (QLayoutItem *it = m_list->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	QStringList voices;
	for (const AudioMixer::Strip &s : m_mixer->strips())
		voices << s.name;
	for (int i = 0; i < m_marks.size(); ++i) {
		auto *row = new QFrame;
		row->setObjectName("faceRow");
		row->setProperty("sel", i == m_selected);
		auto *g = new QVBoxLayout(row);
		g->setContentsMargins(12, 10, 12, 10);
		g->setSpacing(6);
		auto *top = new QHBoxLayout;
		auto *dot = flbl(QString::number(i + 1), "dot");
		dot->setFixedSize(26, 26);
		dot->setStyleSheet(QString("background:%1;").arg(faceColour(i).name()));
		top->addWidget(dot);
		auto *name = new QLineEdit(m_marks[i].name);
		top->addWidget(name, 1);
		auto *del = new QPushButton("✕");
		del->setObjectName("pill");
		del->setFixedWidth(36);
		del->setToolTip(T("Retirer ce visage"));
		top->addWidget(del);
		g->addLayout(top);
		auto *bottom = new QHBoxLayout;
		auto *mic = new QComboBox;
		mic->addItem(T("— pas de micro"), QString());
		for (const QString &v : voices)
			mic->addItem("🎙 " + v, v);
		mic->setCurrentIndex(std::max(0, mic->findData(m_marks[i].voice)));
		bottom->addWidget(mic, 1);
		auto *tight = new QComboBox;
		for (const auto &t : kTightness)
			tight->addItem(T(t.label), t.zoom);
		int best = 0;
		for (int k = 0; k < 3; ++k)
			if (std::abs(kTightness[k].zoom - m_marks[i].zoom) < std::abs(kTightness[best].zoom - m_marks[i].zoom))
				best = k;
		tight->setCurrentIndex(best);
		bottom->addWidget(tight);
		g->addLayout(bottom);
		m_list->addWidget(row);

		connect(name, &QLineEdit::textEdited, this, [this, i](const QString &t) {
			m_marks[i].name = t;
			m_picture->update();
		});
		connect(mic, &QComboBox::currentIndexChanged, this, [this, i, mic, name] {
			const QString before = m_marks[i].voice;
			m_marks[i].voice = mic->currentData().toString();
			// The face was named after its old micro: follow the new one.
			if (!m_marks[i].voice.isEmpty() && (m_marks[i].name == before || m_marks[i].name.startsWith(T("Visage")))) {
				m_marks[i].name = m_marks[i].voice;
				name->setText(m_marks[i].name);
			}
			m_picture->update();
		});
		connect(tight, &QComboBox::currentIndexChanged, this, [this, i, tight] {
			m_marks[i].zoom = tight->currentData().toDouble();
			m_picture->update();
		});
		connect(del, &QPushButton::clicked, this, [this, i] {
			QTimer::singleShot(0, this, [this, i] {
				if (i >= m_marks.size())
					return;
				if (!m_marks[i].existing.isEmpty())
					m_removed << m_marks[i].existing;
				m_marks.removeAt(i);
				m_selected = -1;
				rebuildList();
				m_picture->update();
			});
		});
	}
	if (m_marks.isEmpty()) {
		auto *empty = flbl(T("Aucun visage pour l'instant.\nCliquez sur un visage dans l'image."), "muted");
		empty->setAlignment(Qt::AlignCenter);
		empty->setMinimumHeight(120);
		m_list->addWidget(empty);
	}
	m_list->addStretch();
}

int FaceMarkDialog::apply()
{
	const int cam = cameraShot();
	if (cam < 0)
		return 0;
	auto &rules = m_director->rules();
	const QString camName = m_studio->shots()[cam].name;
	obs_source_t *input = m_studio->shots()[cam].input;
	auto indexOf = [this](const QString &name) {
		const auto &shots = m_studio->shots();
		for (int i = 0; i < shots.size(); ++i)
			if (shots[i].name == name)
				return i;
		return -1;
	};
	// Faces taken away: their shot goes, and no voice calls it any more.
	for (const QString &gone : std::as_const(m_removed)) {
		const int i = indexOf(gone);
		if (i >= 0 && m_studio->shots()[i].input == input)
			m_studio->removeShot(i);
		for (auto it = rules.voiceShot.begin(); it != rules.voiceShot.end();)
			it = it.value() == gone ? rules.voiceShot.erase(it) : std::next(it);
	}
	int made = 0;
	for (Mark &m : m_marks) {
		QString name = m.name.trimmed();
		if (name.isEmpty())
			name = QString(T("Visage %1")).arg(made + 1);
		int shot = indexOf(m.existing.isEmpty() ? name : m.existing);
		if (shot >= 0 && (m_studio->shots()[shot].input != input || m_studio->shots()[shot].layout.zoom <= 1.01))
			shot = -1; // a shot of that name that is not one of this camera's faces
		if (shot < 0) {
			shot = m_studio->duplicateAsView(indexOf(camName));
			if (shot < 0)
				continue;
		}
		m_studio->setView(shot, m.zoom, m.cx, m.cy);
		if (m_studio->shots()[shot].name != name) {
			if (indexOf(name) >= 0 && indexOf(name) != shot)
				name += " · " + T("visage");
			for (auto it = rules.voiceShot.begin(); it != rules.voiceShot.end(); ++it)
				if (it.value() == m_studio->shots()[shot].name)
					it.value() = name;
			m_studio->renameShot(shot, name);
		}
		for (auto it = rules.voiceShot.begin(); it != rules.voiceShot.end();)
			it = (it.value() == name && it.key() != m.voice) ? rules.voiceShot.erase(it) : std::next(it);
		if (!m.voice.isEmpty())
			rules.voiceShot[m.voice] = name;
		m.existing = name;
		++made;
	}
	// The whole camera covers conversations and silences.
	if (made && rules.wideShot.isEmpty())
		rules.wideShot = camName;
	m_director->rulesChanged();
	return made;
}
