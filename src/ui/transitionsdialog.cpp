#include "transitionsdialog.h"
#include "i18n.h"
#include "theme.h"
#include "core/studio.h"
#include <obs-module.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

static const char *kStyle = R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 24px; font-weight: 300; }
QLabel#eyebrow { color: #7EA6FF; font-size: 10px; font-weight: 700; letter-spacing: 2px; }
QLabel#hint { color: #8E9AC8; font-size: 12px; }
QLabel#value { color: white; font-weight: 700; }
QLineEdit { background: #0D1846; border: 1px solid rgba(126,166,255,0.35); border-radius: 12px; padding: 7px 12px; }
QPushButton#chip { background: #0D1846; border: 1px solid rgba(126,166,255,0.30); border-radius: 15px; padding: 6px 14px; }
QPushButton#chip:checked { background: #1A5BFF; border-color: #1A5BFF; font-weight: 700; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 14px; padding: 10px 20px; font-weight: 700; }
QPushButton#ghost { background: transparent; border: 1px solid rgba(126,166,255,0.45); border-radius: 14px; padding: 9px 16px; }
QSlider::groove:horizontal { height: 4px; background: rgba(255,255,255,0.14); border-radius: 2px; }
QSlider::sub-page:horizontal { background: #1A5BFF; border-radius: 2px; }
QSlider::handle:horizontal { background: white; width: 16px; margin: -6px 0; border-radius: 8px; }
QScrollArea { background: transparent; border: none; }
)";

// The two pictures of every preview: scene A (night, red bar) and scene B
// (charter blue, logo). Drawn once.
static const QImage &sampleA(QSize s)
{
	static QImage img;
	if (img.size() != s) {
		img = QImage(s, QImage::Format_ARGB32_Premultiplied);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing);
		p.fillRect(img.rect(), QColor("#0B1238"));
		p.setBrush(QColor("#1C2A6B"));
		p.setPen(Qt::NoPen);
		p.drawEllipse(QPointF(s.width() * 0.32, s.height() * 0.55), s.height() * 0.26, s.height() * 0.26);
		p.drawRoundedRect(QRectF(s.width() * 0.18, s.height() * 0.78, s.width() * 0.28, s.height() * 0.3), 18, 18);
		p.setBrush(QColor("#FF3D57"));
		p.drawRoundedRect(QRectF(s.width() * 0.55, s.height() * 0.66, s.width() * 0.36, s.height() * 0.12), 6, 6);
		p.setPen(Qt::white);
		QFont f("Sora");
		f.setPixelSize(int(s.height() * 0.2));
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(s.width() * 0.55, s.height() * 0.2, s.width() * 0.4, s.height() * 0.4), Qt::AlignCenter, "A");
	}
	return img;
}

static const QImage &sampleB(QSize s)
{
	static QImage img;
	if (img.size() != s) {
		img = QImage(s, QImage::Format_ARGB32_Premultiplied);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing);
		p.fillRect(img.rect(), QColor("#1A5BFF"));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 40));
		p.drawEllipse(QPointF(s.width() * 0.8, s.height() * 0.2), s.height() * 0.5, s.height() * 0.5);
		const QImage logo(":/images/logo_bleu_texteblanc_capsule.png");
		if (!logo.isNull()) {
			const QImage l = logo.scaledToWidth(int(s.width() * 0.42), Qt::SmoothTransformation);
			p.drawImage(QPointF((s.width() - l.width()) / 2.0, s.height() * 0.22), l);
		}
		p.setPen(Qt::white);
		QFont f("Sora");
		f.setPixelSize(int(s.height() * 0.2));
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(0, s.height() * 0.55, s.width(), s.height() * 0.4), Qt::AlignCenter, "B");
	}
	return img;
}

static QString lumaPath(const QString &file)
{
	obs_module_t *mod = obs_get_module("obs-transitions");
	if (!mod)
		return {};
	char *p = obs_find_module_file(mod, QString("luma_wipes/%1").arg(file).toUtf8().constData());
	const QString path = p ? QString::fromUtf8(p) : QString();
	bfree(p);
	return path;
}

// One transition: its preview loops, A → B → A…
class TransitionCard : public QWidget {
public:
	TransitionCard(const Studio::TransitionChoice &c, QWidget *parent) : QWidget(parent), m_choice(c)
	{
		setFixedSize(236, 176);
		setCursor(Qt::PointingHandCursor);
		setToolTip(c.label);
		if (c.key.startsWith("luma_wipe_transition:")) {
			QImage l(lumaPath(c.key.section(':', 1)));
			if (!l.isNull())
				m_luma = l.convertToFormat(QImage::Format_Grayscale8).scaled(kPrev, Qt::IgnoreAspectRatio,
											   Qt::SmoothTransformation);
		}
	}
	const Studio::TransitionChoice &choice() const { return m_choice; }
	void setSelected(bool on)
	{
		m_selected = on;
		update();
	}
	void setCurrent(bool on)
	{
		m_current = on;
		update();
	}
	void setPhase(double t)
	{
		m_t = t;
		update();
	}
	std::function<void()> onClick, onDouble;

protected:
	static constexpr QSize kPrev{220, 124};

	void mousePressEvent(QMouseEvent *) override
	{
		if (onClick)
			onClick();
	}
	void mouseDoubleClickEvent(QMouseEvent *) override
	{
		if (onDouble)
			onDouble();
	}
	void enterEvent(QEnterEvent *) override
	{
		m_hover = true;
		update();
	}
	void leaveEvent(QEvent *) override
	{
		m_hover = false;
		update();
	}

	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF card = QRectF(rect()).adjusted(1, 1, -1, -1);
		p.setPen(QPen(m_selected ? QColor("#1A5BFF") : (m_hover ? QColor(126, 166, 255, 120) : QColor(126, 166, 255, 40)),
			      m_selected ? 2.5 : 1));
		p.setBrush(QColor("#0D1846"));
		p.drawRoundedRect(card, 16, 16);
		const QRect pr(8, 8, kPrev.width(), kPrev.height());
		QPainterPath clip;
		clip.addRoundedRect(pr, 11, 11);
		p.save();
		p.setClipPath(clip);
		drawPreview(p, pr);
		p.restore();
		if (m_current) {
			QRectF pill(pr.x() + 8, pr.y() + 8, 92, 20);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor("#FF3D57"));
			p.drawRoundedRect(pill, 10, 10);
			p.setPen(Qt::white);
			QFont f = font();
			f.setPixelSize(10);
			f.setBold(true);
			p.setFont(f);
			p.drawText(pill, Qt::AlignCenter, T("EN SERVICE"));
		}
		p.setPen(Qt::white);
		QFont f = font();
		f.setPixelSize(13);
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(12, pr.bottom() + 8, width() - 24, 20), Qt::AlignLeft | Qt::AlignVCenter,
			   QFontMetrics(f).elidedText(m_choice.label, Qt::ElideRight, width() - 24));
		f.setBold(false);
		f.setPixelSize(11);
		p.setFont(f);
		p.setPen(QColor("#8E9AC8"));
		p.drawText(QRectF(12, pr.bottom() + 26, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter, m_choice.family);
	}

	void drawPreview(QPainter &p, const QRect &r)
	{
		const QImage &A = sampleA(r.size()), &B = sampleB(r.size());
		// 0..0.2 hold A, 0.2..0.75 transition, 0.75..1 hold B.
		const double k = std::clamp((m_t - 0.2) / 0.55, 0.0, 1.0);
		const double e = k * k * (3 - 2 * k); // ease in-out
		const QString id = m_choice.key.section(':', 0, 0), v = m_choice.key.section(':', 1, 1);
		const double W = r.width(), H = r.height();
		auto dirVec = [&](const QString &d) {
			return d == "left" ? QPointF(-1, 0) : d == "right" ? QPointF(1, 0) : d == "up" ? QPointF(0, -1) : QPointF(0, 1);
		};
		if (id == "cut_transition") {
			p.drawImage(r, k < 0.5 ? A : B);
		} else if (id == "fade_transition") {
			p.drawImage(r, A);
			p.setOpacity(e);
			p.drawImage(r, B);
			p.setOpacity(1);
		} else if (id == "fade_to_color_transition") {
			const QColor c(QString("#%1").arg(v));
			p.drawImage(r, e < 0.5 ? A : B);
			p.setOpacity(1.0 - std::abs(e - 0.5) * 2);
			p.fillRect(r, c);
			p.setOpacity(1);
		} else if (id == "slide_transition") {
			const QPointF d = dirVec(v);
			const QPointF off(d.x() * W * e, d.y() * H * e);
			p.drawImage(QPointF(r.topLeft()) + off, A);
			p.drawImage(QPointF(r.topLeft()) + off - QPointF(d.x() * W, d.y() * H), B);
		} else if (id == "swipe_transition") {
			const QPointF d = dirVec(v);
			const bool in = m_choice.key.section(':', 2, 2) == "in";
			if (in) {
				p.drawImage(r, A);
				p.drawImage(QPointF(r.topLeft()) - QPointF(d.x() * W, d.y() * H) * (1 - e), B);
			} else {
				p.drawImage(r, B);
				p.drawImage(QPointF(r.topLeft()) + QPointF(d.x() * W, d.y() * H) * e, A);
			}
		} else if (id == "studiospace_ruban") {
			p.drawImage(r, e < 0.5 ? A : B);
			const double x = -W * 0.6 + (W * 2.2) * e;
			QPolygonF band{QPointF(r.x() + x, r.y() - 10), QPointF(r.x() + x + W * 0.55, r.y() - 10),
				       QPointF(r.x() + x + W * 0.25, r.bottom() + 10), QPointF(r.x() + x - W * 0.3, r.bottom() + 10)};
			p.setPen(Qt::NoPen);
			p.setBrush(QColor("#1A5BFF"));
			p.drawPolygon(band);
			p.setBrush(QColor(255, 255, 255, 60));
			p.drawPolygon(band.translated(W * 0.12, 0));
		} else if (id == "studiospace_zoom") {
			p.save();
			const double sa = 1 + e * 0.6, sb = 1.35 - 0.35 * e;
			p.translate(r.center());
			p.scale(sa, sa);
			p.setOpacity(1 - e);
			p.drawImage(QPointF(-W / 2, -H / 2), A);
			p.restore();
			p.save();
			p.translate(r.center());
			p.scale(sb, sb);
			p.setOpacity(e);
			p.drawImage(QPointF(-W / 2, -H / 2), B);
			p.restore();
		} else if (id == Studio::kStinger) {
			p.drawImage(r, e < 0.5 ? A : B);
			const double s = std::sin(e * M_PI);
			if (s > 0.01) {
				p.setOpacity(s);
				p.fillRect(r, QColor("#1A5BFF"));
				const QImage logo(":/images/icone_principale_ruban.png");
				if (!logo.isNull()) {
					const QImage l = logo.scaledToHeight(int(H * (0.3 + 0.4 * s)), Qt::SmoothTransformation);
					p.drawImage(QPointF(r.center().x() - l.width() / 2.0, r.center().y() - l.height() / 2.0), l);
				}
				p.setOpacity(1);
			}
		} else if (id == "luma_wipe_transition" && !m_luma.isNull()) {
			// The real wipe: where the shape is darker than the progress, B shows.
			QImage out = A.copy();
			const double soft = 0.08;
			for (int y = 0; y < out.height() && y < m_luma.height(); ++y) {
				QRgb *o = reinterpret_cast<QRgb *>(out.scanLine(y));
				const QRgb *b = reinterpret_cast<const QRgb *>(B.constScanLine(y));
				const uchar *l = m_luma.constScanLine(y);
				for (int x = 0; x < out.width() && x < m_luma.width(); ++x) {
					const double lv = l[x] / 255.0;
					const double a = std::clamp((e * (1 + soft) - lv) / soft, 0.0, 1.0);
					if (a <= 0)
						continue;
					const QRgb ca = o[x], cb = b[x];
					o[x] = qRgb(int(qRed(ca) + (qRed(cb) - qRed(ca)) * a), int(qGreen(ca) + (qGreen(cb) - qGreen(ca)) * a),
						    int(qBlue(ca) + (qBlue(cb) - qBlue(ca)) * a));
				}
			}
			p.drawImage(r, out);
		} else {
			p.drawImage(r, e < 0.5 ? A : B);
		}
	}

private:
	Studio::TransitionChoice m_choice;
	QImage m_luma;
	double m_t = 0;
	bool m_selected = false, m_current = false, m_hover = false;
};

TransitionsDialog::TransitionsDialog(Studio *studio, int shot, QWidget *parent)
	: QDialog(parent), m_studio(studio), m_shot(shot)
{
	setWindowTitle(T("Transitions"));
	setStyleSheet(theme::styleSheet() + kStyle);
	resize(1360, 860);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(24, 20, 24, 18);
	root->setSpacing(12);

	auto *head = new QHBoxLayout;
	auto *titles = new QVBoxLayout;
	auto *h1 = new QLabel(T("Transitions"));
	h1->setObjectName("h1");
	titles->addWidget(h1);
	m_current = new QLabel;
	m_current->setObjectName("hint");
	titles->addWidget(m_current);
	head->addLayout(titles);
	head->addStretch();
	m_search = new QLineEdit;
	m_search->setPlaceholderText(T("Chercher (spirale, glissé, iris…)"));
	m_search->setFixedWidth(280);
	head->addWidget(m_search);
	root->addLayout(head);

	auto *chips = new QHBoxLayout;
	chips->setSpacing(8);
	QStringList families{QString()};
	for (const auto &c : Studio::allTransitions())
		if (!families.contains(c.family))
			families << c.family;
	for (const QString &f : families) {
		int n = 0;
		for (const auto &c : Studio::allTransitions())
			n += f.isEmpty() || c.family == f;
		auto *b = new QPushButton(QString("%1  %2").arg(f.isEmpty() ? T("Toutes") : f).arg(n));
		b->setObjectName("chip");
		b->setCheckable(true);
		b->setChecked(f.isEmpty());
		connect(b, &QPushButton::clicked, this, [this, f] {
			m_family = f;
			rebuild();
		});
		m_chips << b;
		chips->addWidget(b);
	}
	chips->addStretch();
	root->addLayout(chips);

	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	auto *gridHost = new QWidget;
	gridHost->setStyleSheet("background: transparent;");
	m_grid = new QGridLayout(gridHost);
	m_grid->setSpacing(14);
	m_grid->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	scroll->setWidget(gridHost);
	root->addWidget(scroll, 1);

	for (const auto &c : Studio::allTransitions()) {
		auto *card = new TransitionCard(c, gridHost);
		const QString key = c.key;
		card->onClick = [this, key] { choose(key); };
		card->onDouble = [this, key] {
			choose(key);
			if (!ensureStinger(key))
				return;
			m_studio->setTransition(key);
			m_studio->setDurationMs(m_ms->value());
			rebuild();
		};
		m_cards << card;
	}

	auto *foot = new QHBoxLayout;
	foot->setSpacing(12);
	m_choice = new QLabel;
	m_choice->setObjectName("value");
	foot->addWidget(m_choice);
	foot->addSpacing(18);
	auto *dl = new QLabel(T("DURÉE"));
	dl->setObjectName("eyebrow");
	foot->addWidget(dl);
	m_ms = new QSlider(Qt::Horizontal);
	m_ms->setRange(100, 3000);
	m_ms->setSingleStep(50);
	m_ms->setValue(studio->durationMs());
	m_ms->setFixedWidth(240);
	foot->addWidget(m_ms);
	m_msLabel = new QLabel;
	m_msLabel->setObjectName("value");
	m_msLabel->setMinimumWidth(52);
	foot->addWidget(m_msLabel);
	foot->addStretch();
	m_forScene = new QPushButton(T("Seulement pour arriver sur cette scène"));
	m_forScene->setObjectName("ghost");
	m_forScene->setVisible(shot >= 0);
	foot->addWidget(m_forScene);
	auto *use = new QPushButton(T("Utiliser pour toute la régie"));
	use->setObjectName("primary");
	foot->addWidget(use);
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("ghost");
	foot->addWidget(close);
	root->addLayout(foot);

	auto showMs = [this] { m_msLabel->setText(QString("%1 s").arg(m_ms->value() / 1000.0, 0, 'f', 1)); };
	showMs();
	connect(m_ms, &QSlider::valueChanged, this, showMs);
	connect(m_search, &QLineEdit::textChanged, this, &TransitionsDialog::rebuild);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(use, &QPushButton::clicked, this, [this] {
		if (m_selected.isEmpty() || !ensureStinger(m_selected))
			return;
		m_studio->setTransition(m_selected);
		m_studio->setDurationMs(m_ms->value());
		rebuild();
	});
	connect(m_forScene, &QPushButton::clicked, this, [this] {
		if (m_selected.isEmpty() || m_shot < 0 || !ensureStinger(m_selected))
			return;
		m_studio->setSceneTransition(m_shot, m_selected, m_ms->value());
		rebuild();
	});

	// One clock for every preview.
	auto *clock = new QTimer(this);
	auto *elapsed = new QElapsedTimer;
	elapsed->start();
	connect(clock, &QTimer::timeout, this, [this, elapsed] {
		const double cycle = 2200.0;
		const double t = std::fmod(double(elapsed->elapsed()), cycle) / cycle;
		for (TransitionCard *c : m_cards)
			if (c->isVisible())
				c->setPhase(t);
	});
	connect(this, &QObject::destroyed, [elapsed] { delete elapsed; });
	clock->start(40);

	m_selected = shot >= 0 && !studio->shots()[shot].transition.isEmpty() ? studio->shots()[shot].transition
									     : studio->transitionId();
	rebuild();
	choose(m_selected);
}

void TransitionsDialog::rebuild()
{
	for (QPushButton *b : m_chips)
		b->setChecked(b->text().startsWith(m_family.isEmpty() ? T("Toutes") : m_family));
	while (m_grid->count())
		m_grid->takeAt(0);
	const QString q = m_search->text().trimmed();
	const QString sceneKey = m_shot >= 0 ? m_studio->shots()[m_shot].transition : QString();
	int n = 0;
	const int perRow = 5;
	for (TransitionCard *c : m_cards) {
		const auto &ch = c->choice();
		const bool show = (m_family.isEmpty() || ch.family == m_family) &&
				  (q.isEmpty() || ch.label.contains(q, Qt::CaseInsensitive) || ch.family.contains(q, Qt::CaseInsensitive));
		c->setVisible(show);
		c->setCurrent(ch.key == m_studio->transitionId() || (!sceneKey.isEmpty() && ch.key == sceneKey));
		if (show) {
			m_grid->addWidget(c, n / perRow, n % perRow);
			++n;
		}
	}
	QString cur = QString(T("Régie : %1, %2 s")).arg(Studio::transitionLabel(m_studio->transitionId()))
			      .arg(m_studio->durationMs() / 1000.0, 0, 'f', 1);
	if (m_shot >= 0)
		cur += QString(T("   ·   Scène « %1 » : %2")).arg(m_studio->shots()[m_shot].name,
							  sceneKey.isEmpty() ? T("celle de la régie") : Studio::transitionLabel(sceneKey));
	m_current->setText(cur + T("   ·   Clic = choisir, double-clic = utiliser tout de suite"));
}

void TransitionsDialog::choose(const QString &key)
{
	m_selected = key;
	for (TransitionCard *c : m_cards)
		c->setSelected(c->choice().key == key);
	m_choice->setText(QString(T("Choix : %1")).arg(Studio::transitionLabel(key)));
}

bool TransitionsDialog::ensureStinger(const QString &key)
{
	if (key != Studio::kStinger || !m_studio->stingerFile().isEmpty())
		return true;
	const QString f = QFileDialog::getOpenFileName(this, T("Vidéo de transition"), {},
						       T("Vidéos (*.mov *.webm *.mp4 *.mkv)"));
	if (f.isEmpty())
		return false;
	const int ms = QInputDialog::getInt(this, T("Vidéo de transition"),
					    T("À quel moment de la vidéo couper (millisecondes) ?"), 500, 0, 10000, 50);
	m_studio->setStinger(f, ms);
	return true;
}

bool TransitionsDialog::capture(const QString &file)
{
	show();
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < 1200)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
	return grab().save(file);
}
