#include "aidialogs.h"
#include "i18n.h"
#include "theme.h"
#include "core/audiomixer.h"
#include "core/autodirector.h"
#include "core/ptz.h"
#include "core/studio.h"
#include "core/transcriber.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <functional>
#include <memory>

static QLabel *albl(const QString &text, const char *name)
{
	auto *l = new QLabel(text);
	l->setObjectName(name);
	return l;
}

static const char *kAiStyle = R"(
QDialog { background: #070B24; }
QLabel#h1 { font-family: "Sora"; font-size: 22px; font-weight: 300; }
QFrame#card { background: #0D1846; border-radius: 16px; }
QFrame#subtitle { background: rgba(7,11,36,0.9); border: 1px solid rgba(126,166,255,0.35); border-radius: 14px; }
QLabel#now { font-size: 20px; font-weight: 600; color: white; }
QLabel#last { font-size: 13px; color: rgba(255,255,255,0.6); }
QLineEdit { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QComboBox { background: #070B24; color: white; border: 1px solid rgba(126,166,255,0.45); border-radius: 10px; padding: 6px 10px; }
QPushButton#primary { background: #1A5BFF; border: none; border-radius: 15px; padding: 8px 18px; font-weight: 700; }
QPushButton#primary[live="true"] { background: #FF3D57; }
QPushButton#primary:disabled { background: rgba(26,91,255,0.35); color: rgba(255,255,255,0.5); }
QProgressBar { background: #070B24; border: 1px solid rgba(126,166,255,0.35); border-radius: 7px; height: 14px; text-align: center; color: white; font-size: 10px; }
QProgressBar::chunk { background: #7EA6FF; border-radius: 6px; }
)";

SubtitlesDialog::SubtitlesDialog(Transcriber *t, bool *onAir, QWidget *parent) : QDialog(parent), m_t(t)
{
	setWindowTitle(T("Sous-titres en direct"));
	setStyleSheet(theme::styleSheet() + kAiStyle);
	resize(900, 600);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(14);
	auto *head = new QHBoxLayout;
	head->addWidget(albl(T("Sous-titres <b>en direct</b>"), "h1"));
	head->addStretch();
	head->addWidget(albl(T("Reconnaissance sur cet ordinateur · marche sans Internet"), "muted"));
	root->addLayout(head);

	// What is being heard, as it will appear.
	auto *sub = new QFrame;
	sub->setObjectName("subtitle");
	auto *sv = new QVBoxLayout(sub);
	sv->setContentsMargins(20, 16, 20, 16);
	m_last = albl("", "last");
	m_last->setWordWrap(true);
	m_now = albl(T("Les mots entendus s'afficheront ici."), "now");
	m_now->setWordWrap(true);
	m_now->setMinimumHeight(56);
	sv->addWidget(m_last);
	sv->addWidget(m_now);
	root->addWidget(sub);

	auto *card = new QFrame;
	card->setObjectName("card");
	auto *grid = new QGridLayout(card);
	grid->setContentsMargins(20, 16, 20, 16);
	grid->setHorizontalSpacing(14);
	grid->setVerticalSpacing(10);
	grid->addWidget(albl(T("LANGUE PARLÉE"), "eyebrow"), 0, 0);
	m_lang = new QComboBox;
	for (const auto &[id, label] : Transcriber::languages())
		m_lang->addItem(label, id);
	m_lang->setCurrentIndex(std::max(0, m_lang->findData(t->language())));
	grid->addWidget(m_lang, 1, 0);
	m_translate = new QCheckBox(T("Traduire en anglais"));
	m_translate->setChecked(t->translate());
	grid->addWidget(m_translate, 2, 0);

	grid->addWidget(albl(T("MODÈLE DE RECONNAISSANCE"), "eyebrow"), 0, 1);
	m_model = new QComboBox;
	for (const Transcriber::Model &m : Transcriber::models())
		m_model->addItem(QString("%1 · %2 Mo").arg(m.label).arg(m.sizeMb), m.id);
	m_model->setCurrentIndex(std::max(0, m_model->findData(t->modelId())));
	grid->addWidget(m_model, 1, 1);
	auto *dl = new QHBoxLayout;
	m_download = new QPushButton(T("Télécharger le modèle"));
	m_download->setObjectName("pill");
	m_progress = new QProgressBar;
	m_progress->setRange(0, 100);
	m_progress->setVisible(false);
	dl->addWidget(m_download);
	dl->addWidget(m_progress, 1);
	grid->addLayout(dl, 2, 1);

	grid->addWidget(albl(T("NOMS ET MOTS À BIEN ÉCRIRE"), "eyebrow"), 3, 0, 1, 2);
	m_vocab = new QLineEdit(t->vocabulary());
	m_vocab->setPlaceholderText(T("StudioSpace, Pasteur Mukendi, Gombe, Alléluia…"));
	m_vocab->setToolTip(T("Séparés par des virgules. Ils guident la reconnaissance et gardent leur orthographe."));
	connect(m_vocab, &QLineEdit::textChanged, this, [this](const QString &v) { m_t->setVocabulary(v); });
	grid->addWidget(m_vocab, 4, 0, 1, 2);

	grid->addWidget(albl(T("OÙ LES MONTRER"), "eyebrow"), 5, 0, 1, 2);
	auto *air = new QCheckBox(T("À l'antenne, dans l'image (habillage « Sous-titres »)"));
	air->setChecked(*onAir);
	connect(air, &QCheckBox::toggled, this, [onAir](bool on) { *onAir = on; });
	grid->addWidget(air, 6, 0, 1, 2);
	auto *cc = new QCheckBox(T("Sur les plateformes : sous-titres que chaque spectateur active (bouton CC de YouTube, Facebook, Twitch…)"));
	cc->setChecked(t->captions());
	connect(cc, &QCheckBox::toggled, this, [this](bool on) { m_t->setCaptions(on); });
	grid->addWidget(cc, 7, 0, 1, 2);
	auto *srt = albl(T("Pendant l'enregistrement, un fichier .srt est écrit à côté de la vidéo, pour le montage."),
			 "muted");
	srt->setWordWrap(true);
	grid->addWidget(srt, 8, 0, 1, 2);
	grid->setColumnStretch(0, 1);
	grid->setColumnStretch(1, 1);
	root->addWidget(card);

	m_state = albl("", "muted");
	m_state->setWordWrap(true);
	root->addWidget(m_state);
	root->addStretch();

	auto *foot = new QHBoxLayout;
	foot->addStretch();
	m_start = new QPushButton;
	m_start->setObjectName("primary");
	m_start->setCursor(Qt::PointingHandCursor);
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	foot->addWidget(m_start);
	foot->addWidget(close);
	root->addLayout(foot);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);

	connect(m_lang, &QComboBox::currentIndexChanged, this, [this] { m_t->setLanguage(m_lang->currentData().toString()); });
	connect(m_translate, &QCheckBox::toggled, this, [this](bool on) { m_t->setTranslate(on); });
	connect(m_model, &QComboBox::currentIndexChanged, this, [this] {
		m_t->setModelId(m_model->currentData().toString());
		refresh();
	});
	connect(m_download, &QPushButton::clicked, this, [this] {
		m_t->downloadModel();
		refresh();
	});
	connect(m_t, &Transcriber::downloadProgress, this, [this](int p) {
		m_progress->setValue(std::max(0, p));
		if (p < 0)
			m_state->setText(T("Le téléchargement a échoué. Vérifiez la connexion puis réessayez."));
		refresh();
	});
	connect(m_t, &Transcriber::modelChanged, this, &SubtitlesDialog::refresh);
	connect(m_t, &Transcriber::stateChanged, this, &SubtitlesDialog::refresh);
	connect(m_start, &QPushButton::clicked, this, [this] {
		if (m_t->running()) {
			m_t->stop();
		} else {
			QString err;
			if (!m_t->start(&err))
				QMessageBox::warning(this, T("Sous-titres"), err);
		}
		refresh();
	});
	connect(m_t, &Transcriber::partial, this, [this](const QString &s) {
		if (!s.isEmpty())
			m_now->setText(s);
	});
	connect(m_t, &Transcriber::line, this, [this](const QString &s) {
		m_last->setText(s);
		m_now->setText(QString());
	});
	refresh();
}

void SubtitlesDialog::refresh()
{
	const bool ready = m_t->modelReady();
	const bool busy = m_t->downloading();
	m_download->setVisible(!ready);
	m_download->setEnabled(!busy);
	m_progress->setVisible(busy);
	m_model->setEnabled(!m_t->running() && !busy);
	m_lang->setEnabled(!m_t->running());
	m_translate->setEnabled(!m_t->running());
	m_vocab->setEnabled(!m_t->running());
	m_start->setEnabled(ready && Transcriber::builtIn());
	m_start->setText(m_t->running() ? T("■  Arrêter les sous-titres") : T("●  Lancer les sous-titres"));
	m_start->setProperty("live", m_t->running());
	m_start->style()->unpolish(m_start);
	m_start->style()->polish(m_start);
	if (!Transcriber::builtIn())
		m_state->setText(T("Cette version n'a pas la reconnaissance vocale."));
	else if (busy)
		m_state->setText(T("Téléchargement du modèle… (une seule fois)"));
	else if (!ready)
		m_state->setText(T("Le modèle se télécharge une seule fois, puis tout se passe sur cet ordinateur."));
	else if (m_t->running())
		m_state->setText(T("À l'écoute du son du programme."));
	else
		m_state->setText(T("Prêt."));
}

DirectorRulesDialog::DirectorRulesDialog(AutoDirector *d, AudioMixer *mixer, Studio *studio, QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle(T("Réalisateur auto"));
	setStyleSheet(theme::styleSheet() + kAiStyle);
	resize(980, 760);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(12);
	auto *head = new QHBoxLayout;
	head->addWidget(albl(T("Réalisateur <b>auto</b>"), "h1"));
	head->addStretch();
	auto *pair = new QPushButton(T("Associer automatiquement"));
	pair->setObjectName("pill");
	pair->setToolTip(T("Chaque voix prend le plan du même nom : caméras avec son, invités, micro nommé comme un plan."));
	head->addWidget(pair);
	root->addLayout(head);

	QStringList shots;
	for (const Shot &s : studio->shots())
		shots << s.name;
	auto shotCombo = [&](const QString &current, bool allowNone) {
		auto *c = new QComboBox;
		if (allowNone)
			c->addItem(T("— (pas de plan)"), QString());
		for (const QString &s : shots)
			c->addItem(s, s);
		c->setCurrentIndex(std::max(0, c->findData(current)));
		return c;
	};
	auto cameraOf = [studio](const QString &shot) -> obs_source_t * {
		for (const Shot &s : studio->shots())
			if (s.name == shot)
				return s.input;
		return nullptr;
	};

	auto *card = new QFrame;
	card->setObjectName("card");
	auto *g = new QGridLayout(card);
	g->setContentsMargins(20, 16, 20, 16);
	g->setVerticalSpacing(8);
	g->addWidget(albl(T("QUAND CETTE VOIX PARLE"), "eyebrow"), 0, 0);
	g->addWidget(albl(T("ON MONTRE CE PLAN"), "eyebrow"), 0, 1);
	g->addWidget(albl(T("LA CAMÉRA PTZ VA EN"), "eyebrow"), 0, 2);
	int row = 1;
	auto refreshers = std::make_shared<QVector<std::function<void()>>>();
	QStringList voices;
	for (const AudioMixer::Strip &s : mixer->strips()) {
		voices << s.name;
		auto *name = new QLabel(QString("%1  <span style='color:rgba(255,255,255,0.45);font-size:11px'>%2</span>")
						.arg(s.name.toHtmlEscaped(), s.kind));
		name->setObjectName("stripName");
		g->addWidget(name, row, 0);
		auto *c = shotCombo(d->rules().voiceShot.value(s.name), true);
		auto *pos = new QComboBox;
		pos->addItem(T("Ne bouge pas"), -1);
		for (int i = 0; i < 8; ++i)
			pos->addItem(QString(T("Position %1")).arg(i + 1), i);
		const QString voice = s.name;
		auto sync = [d, c, pos, voice, cameraOf] {
			const QSignalBlocker b1(c), b2(pos);
			c->setCurrentIndex(std::max(0, c->findData(d->rules().voiceShot.value(voice))));
			obs_source_t *cam = cameraOf(c->currentData().toString());
			const bool can = cam && Ptz::controllable(cam);
			pos->setEnabled(can);
			pos->setToolTip(can ? T("Une seule caméra peut filmer plusieurs personnes : elle tourne vers celle qui parle.")
					    : T("Ce plan n'a pas de caméra PTZ pilotable (réglage dans Caméras PTZ)."));
			pos->setCurrentIndex(can ? std::max(0, pos->findData(d->rules().voicePreset.value(voice, -1))) : 0);
		};
		sync();
		refreshers->append(sync);
		connect(c, &QComboBox::currentIndexChanged, this, [d, c, voice, sync] {
			if (c->currentData().toString().isEmpty())
				d->rules().voiceShot.remove(voice);
			else
				d->rules().voiceShot[voice] = c->currentData().toString();
			d->rulesChanged();
			sync();
		});
		connect(pos, &QComboBox::currentIndexChanged, this, [d, pos, voice] {
			if (pos->currentData().toInt() < 0)
				d->rules().voicePreset.remove(voice);
			else
				d->rules().voicePreset[voice] = pos->currentData().toInt();
			d->rulesChanged();
		});
		g->addWidget(c, row, 1);
		g->addWidget(pos, row++, 2);
	}
	if (row == 1)
		g->addWidget(albl(T("Ajoutez des micros dans la console (touche C)."), "muted"), row++, 0, 1, 3);
	g->addWidget(albl(T("Plan large (conversation, silence)"), "stripName"), row, 0);
	auto *wide = shotCombo(d->rules().wideShot, true);
	connect(wide, &QComboBox::currentIndexChanged, this, [d, wide] {
		d->rules().wideShot = wide->currentData().toString();
		d->rulesChanged();
	});
	refreshers->append([d, wide] {
		const QSignalBlocker b(wide);
		wide->setCurrentIndex(std::max(0, wide->findData(d->rules().wideShot)));
	});
	g->addWidget(wide, row++, 1);
	g->addWidget(albl(T("Voix prioritaire (pasteur, animateur)"), "stripName"), row, 0);
	auto *prio = new QComboBox;
	prio->addItem(T("Aucune"), QString());
	for (const QString &v : voices)
		prio->addItem(v, v);
	prio->setCurrentIndex(std::max(0, prio->findData(d->rules().priorityVoice)));
	prio->setToolTip(T("Quand elle parle, elle passe à l'antenne même si d'autres parlent aussi."));
	connect(prio, &QComboBox::currentIndexChanged, this, [d, prio] {
		d->rules().priorityVoice = prio->currentData().toString();
		d->rulesChanged();
	});
	g->addWidget(prio, row++, 1);
	g->setColumnStretch(1, 1);
	g->setColumnStretch(2, 1);
	root->addWidget(card);

	auto *timing = new QFrame;
	timing->setObjectName("card");
	auto *tg = new QGridLayout(timing);
	tg->setContentsMargins(20, 16, 20, 16);
	auto *paceRow = new QHBoxLayout;
	paceRow->addWidget(albl(T("RYTHME"), "eyebrow"));
	QVector<QPushButton *> paceButtons;
	for (const auto &[id, label] : {std::pair{"calme", T("Calme · culte, interview")}, std::pair{"normal", T("Normal")},
					std::pair{"vif", T("Vif · débat, live")}}) {
		auto *b = new QPushButton(label);
		b->setObjectName("pill");
		b->setCheckable(true);
		b->setProperty("pace", QString(id));
		paceRow->addWidget(b);
		paceButtons << b;
	}
	paceRow->addStretch();
	tg->addLayout(paceRow, 0, 0, 1, 3);
	int tr = 1;
	auto slider = [&](const QString &label, int min, int max, std::function<int()> get, const QString &unit,
			  std::function<void(int)> apply) {
		tg->addWidget(albl(label, "stripName"), tr, 0);
		auto *s = new QSlider(Qt::Horizontal);
		s->setRange(min, max);
		auto *v = albl("", "muted");
		v->setMinimumWidth(70);
		const bool never = unit.startsWith('0'); // "0…": 0 means never
		const QString u = never ? unit.mid(1) : unit;
		auto show = [v, u, never](int x) {
			v->setText(never && x == 0 ? T("jamais") : QString(u).arg(x / 10.0, 0, 'f', 1));
		};
		s->setValue(get());
		show(s->value());
		connect(s, &QSlider::valueChanged, this, [show, apply, d](int x) {
			show(x);
			apply(x);
			d->rulesChanged();
		});
		refreshers->append([s, get, show] {
			const QSignalBlocker b(s);
			s->setValue(get());
			show(s->value());
		});
		tg->addWidget(s, tr, 1);
		tg->addWidget(v, tr++, 2);
	};
	slider(T("Durée minimum d'un plan"), 10, 150, [d] { return d->rules().minShotMs / 100; }, T("%1 s"),
	       [d](int x) { d->rules().minShotMs = x * 100; });
	slider(T("Temps de réaction à une voix"), 3, 30, [d] { return d->rules().reactMs / 100; }, T("%1 s"),
	       [d](int x) { d->rules().reactMs = x * 100; });
	slider(T("Plan large après un silence de"), 20, 200, [d] { return d->rules().silenceMs / 100; }, T("%1 s"),
	       [d](int x) { d->rules().silenceMs = x * 100; });
	slider(T("Plan large quand plusieurs parlent depuis"), 10, 100, [d] { return d->rules().duoMs / 100; }, T("%1 s"),
	       [d](int x) { d->rules().duoMs = x * 100; });
	slider(T("Plan de coupe quand une personne parle depuis"), 0, 900, [d] { return d->rules().cutawayMs / 100; },
	       "0" + T("%1 s"), [d](int x) { d->rules().cutawayMs = x * 100; });
	slider(T("Temps pour que la caméra PTZ tourne"), 5, 50, [d] { return d->rules().moveMs / 100; }, T("%1 s"),
	       [d](int x) { d->rules().moveMs = x * 100; });
	slider(T("Niveau d'une voix (plus bas = plus sensible)"), -600, -150, [d] { return int(d->rules().thresholdDb * 10); },
	       T("%1 dB"), [d](int x) { d->rules().thresholdDb = x / 10.0f; });
	auto *smooth = new QCheckBox(T("Passer d'un plan à l'autre avec la transition (sinon coupe sèche)"));
	smooth->setChecked(d->rules().smooth);
	connect(smooth, &QCheckBox::toggled, this, [d](bool on) {
		d->rules().smooth = on;
		d->rulesChanged();
	});
	tg->addWidget(smooth, tr++, 0, 1, 3);
	tg->setColumnStretch(1, 1);
	root->addWidget(timing);
	root->addStretch();

	auto refreshAll = [refreshers, paceButtons, d] {
		for (const auto &f : *refreshers)
			f();
		const QString pace = AutoDirector::paceOf(d->rules());
		for (QPushButton *b : paceButtons) {
			const QSignalBlocker bl(b);
			b->setChecked(b->property("pace").toString() == pace);
		}
	};
	for (QPushButton *b : paceButtons)
		connect(b, &QPushButton::clicked, this, [b, d, refreshAll] {
			AutoDirector::applyPace(d->rules(), b->property("pace").toString());
			d->rulesChanged();
			refreshAll();
		});
	connect(pair, &QPushButton::clicked, this, [d, refreshAll, pair] {
		const int n = d->autoPair();
		pair->setText(n ? QString(T("%1 voix associée(s)")).arg(n) : T("Rien de nouveau à associer"));
		refreshAll();
	});
	refreshAll();

	auto *foot = new QHBoxLayout;
	foot->addWidget(albl(T("Vous gardez la main : une touche de plan (1-9, Espace, Entrée) reprend la réalisation."), "muted"));
	foot->addStretch();
	auto *close = new QPushButton(T("Fermer"));
	close->setObjectName("pill");
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	foot->addWidget(close);
	root->addLayout(foot);
}
