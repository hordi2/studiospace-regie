#include "subjecttrack.h"
#include "appsettings.h"
#include "engine.h"
#include "facefind.h"
#include "studio.h"
#include "ui/i18n.h"
#include <obs.h>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
// How much of the picture's height the frame shows, in face heights, and
// where the face sits (face centre to frame centre, in face heights).
struct Shape {
	double heights, drop;
};
const Shape kShape[] = {{7.5, 2.6}, {4.2, 1.1}, {2.4, 0.35}};
const double kDead[] = {0.015, 0.035, 0.07}; // threshold: share of the frame
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
} // namespace

SubjectTracker::SubjectTracker(Studio *studio, Engine *engine, QObject *parent)
	: QObject(parent), m_studio(studio), m_engine(engine), m_timer(new QTimer(this))
{
	load();
	m_enabled = appsettings::get("suivi/actif", true).toBool();
	m_timer->setInterval(250);
	connect(m_timer, &QTimer::timeout, this, &SubjectTracker::step);
	m_timer->start();
}

void SubjectTracker::setEnabled(bool on)
{
	if (on == m_enabled)
		return;
	m_enabled = on;
	appsettings::set("suivi/actif", on);
	emit enabledChanged(on);
}

void SubjectTracker::setFramingAll(int framing)
{
	for (auto it = m_follow.begin(); it != m_follow.end(); ++it)
		it->framing = std::clamp(framing, 0, 2);
	save();
	emit changed();
}

QString SubjectTracker::framingLabel(int f)
{
	return f == Tight ? T("Serré (tête et épaules)") : f == Medium ? T("Moyen (jusqu'à la taille)") : T("Large (de la tête aux pieds)");
}

QString SubjectTracker::thresholdLabel(int t)
{
	return t == Low ? T("Faible (suit chaque pas)") : t == High ? T("Fort (bouge seulement aux grands déplacements)") : T("Moyen");
}

int SubjectTracker::indexOf(const QString &shot) const
{
	const auto &s = m_studio->shots();
	for (int i = 0; i < s.size(); ++i)
		if (s[i].name == shot)
			return i;
	return -1;
}

void SubjectTracker::setFollow(const QString &shot, const Follow &f)
{
	m_follow[shot] = f;
	save();
	emit changed();
}

void SubjectTracker::remove(const QString &shot)
{
	m_follow.remove(shot);
	save();
	emit changed();
}

int SubjectTracker::createShot(int cam)
{
	const auto &s = m_studio->shots();
	if (cam < 0 || cam >= s.size())
		return -1;
	const QString base = QString(T("Suivi · %1")).arg(s[cam].name);
	QString name = base;
	for (int n = 2; indexOf(name) >= 0; ++n)
		name = QString("%1 %2").arg(base).arg(n);
	const int i = m_studio->duplicateAsView(cam);
	if (i < 0)
		return -1;
	m_studio->renameShot(i, name);
	m_studio->setView(i, 1.0, 0.5, 0.5);
	m_follow[name] = Follow();
	save();
	emit changed();
	return i;
}

void SubjectTracker::lock(const QString &shot, const QRectF &face)
{
	Follow f = m_follow.value(shot);
	f.at = face.center();
	f.faceH = face.height();
	f.locked = true;
	f.lastSeenMs = now();
	setFollow(shot, f);
}

void SubjectTracker::unlock(const QString &shot)
{
	Follow f = m_follow.value(shot);
	f.locked = false;
	setFollow(shot, f);
}

void SubjectTracker::setHold(const QString &shot, bool on)
{
	Follow f = m_follow.value(shot);
	f.hold = on;
	setFollow(shot, f);
}

bool SubjectTracker::anyHold() const
{
	for (const Follow &f : m_follow)
		if (f.hold)
			return true;
	return false;
}

void SubjectTracker::setHoldAll(bool on)
{
	for (Follow &f : m_follow)
		f.hold = on;
	save();
	emit changed();
}

QVector<QRectF> SubjectTracker::faces(obs_source_t *cam, const QRectF &zone) const
{
	if (!cam)
		return {};
	const uint32_t sw = obs_source_get_width(cam), sh = obs_source_get_height(cam);
	if (!sw || !sh)
		return {};
	const QImage img = m_engine->grabSource(cam, 640, std::max<uint32_t>(2, uint32_t(640.0 * sh / sw)), true);
	if (img.isNull())
		return {};
	QVector<QRectF> out;
	for (const QRectF &r : facefind::faces(img))
		if (zone.isEmpty() || zone.contains(r.center()))
			out << r;
	return out;
}

QRectF SubjectTracker::frameFor(const Follow &f) const
{
	const Shape &s = kShape[std::clamp(f.framing, 0, 2)];
	const double h = std::clamp(f.faceH * s.heights, 0.25, 1.0);
	const double cy = f.at.y() + f.faceH * s.drop, cx = f.at.x();
	QRectF r(cx - h / 2, cy - h / 2, h, h); // same shape as the picture: w and h are both 1/zoom
	r.moveLeft(std::clamp(r.left(), 0.0, 1.0 - h));
	r.moveTop(std::clamp(r.top(), 0.0, 1.0 - h));
	return r;
}

int SubjectTracker::step()
{
	if (m_follow.isEmpty() || !m_enabled)
		return 0;
	int moved = 0;
	QHash<obs_source_t *, QVector<QRectF>> seen; // one detection per camera per pass
	for (auto it = m_follow.begin(); it != m_follow.end(); ++it) {
		Follow &f = it.value();
		const int i = indexOf(it.key());
		if (i < 0 || !f.locked || f.hold)
			continue;
		const Shot &shot = m_studio->shots()[i];
		if (!seen.contains(shot.input))
			seen[shot.input] = faces(shot.input);
		// The chosen person: the face nearest to where they were, inside the zone.
		const QVector<QRectF> &found = seen[shot.input];
		double best = 1e9;
		QRectF pick;
		for (const QRectF &r : found) {
			if (!f.zone.isEmpty() && !f.zone.contains(r.center()))
				continue;
			const double d = std::hypot(r.center().x() - f.at.x(), r.center().y() - f.at.y());
			// A person moves little in a quarter of a second; a face of another size is someone else.
			const double ratio = r.height() / std::max(0.01, f.faceH);
			if (d < std::max(0.12, f.faceH * 2.5) && ratio > 0.6 && ratio < 1.6 && d < best) {
				best = d;
				pick = r;
			}
		}
		if (!pick.isNull()) {
			f.at += (pick.center() - f.at) * 0.6;
			f.faceH += (pick.height() - f.faceH) * 0.2;
			f.lastSeenMs = now();
		}
		// Move the frame only past the threshold, a part of the way each time.
		const QRectF want = frameFor(f);
		const double zoom = 1.0 / want.height();
		const double cx = want.center().x(), cy = want.center().y();
		const double dead = kDead[std::clamp(f.threshold, 0, 2)] / shot.layout.zoom;
		const double dx = cx - shot.layout.cx, dy = cy - shot.layout.cy;
		// Zoom hysteresis: start past 12 %, then go on until within 3 %.
		const double zgap = std::abs(zoom / shot.layout.zoom - 1.0);
		f.zooming = f.zooming ? zgap > 0.03 : zgap > 0.12;
		const bool zoomOff = f.zooming;
		if (std::abs(dx) < dead && std::abs(dy) < dead && !zoomOff)
			continue;
		m_studio->followView(i, shot.layout.cx + dx * 0.35, shot.layout.cy + dy * 0.35,
				     zoomOff ? shot.layout.zoom + (zoom - shot.layout.zoom) * 0.35 : -1);
		++moved;
	}
	return moved;
}

void SubjectTracker::save() const
{
	QJsonArray a;
	for (auto it = m_follow.cbegin(); it != m_follow.cend(); ++it) {
		const Follow &f = it.value();
		a.append(QJsonObject{{"plan", it.key()}, {"x", f.at.x()}, {"y", f.at.y()}, {"h", f.faceH},
				     {"verrou", f.locked}, {"cadrage", f.framing}, {"seuil", f.threshold},
				     {"zone", QJsonArray{f.zone.x(), f.zone.y(), f.zone.width(), f.zone.height()}}});
	}
	appsettings::set("suivi/plans", QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact)));
}

void SubjectTracker::load()
{
	const QJsonArray a = QJsonDocument::fromJson(appsettings::get("suivi/plans").toString().toUtf8()).array();
	for (const auto &v : a) {
		const QJsonObject o = v.toObject();
		Follow f;
		f.at = QPointF(o.value("x").toDouble(0.5), o.value("y").toDouble(0.4));
		f.faceH = o.value("h").toDouble(0.08);
		f.locked = o.value("verrou").toBool();
		f.framing = o.value("cadrage").toInt();
		f.threshold = o.value("seuil").toInt(Mid);
		const QJsonArray z = o.value("zone").toArray();
		if (z.size() == 4)
			f.zone = QRectF(z[0].toDouble(), z[1].toDouble(), z[2].toDouble(), z[3].toDouble());
		m_follow[o.value("plan").toString()] = f;
	}
}
