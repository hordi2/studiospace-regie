#include "facetrack.h"
#include "appsettings.h"
#include "autodirector.h"
#include "engine.h"
#include "facefind.h"
#include "studio.h"
#include <obs.h>
#include <QTimer>
#include <cmath>

FaceTracker::FaceTracker(Studio *studio, AutoDirector *director, Engine *engine, QObject *parent)
	: QObject(parent), m_studio(studio), m_director(director), m_engine(engine), m_timer(new QTimer(this))
{
	m_timer->setInterval(500);
	connect(m_timer, &QTimer::timeout, this, &FaceTracker::step);
	setEnabled(appsettings::get("visages/suivre", false).toBool());
}

void FaceTracker::setEnabled(bool on)
{
	if (on == m_on)
		return;
	m_on = on;
	appsettings::set("visages/suivre", on);
	m_target.clear();
	if (on)
		m_timer->start();
	else
		m_timer->stop();
	emit enabledChanged(on);
}

int FaceTracker::step()
{
	const auto &shots = m_studio->shots();
	const auto &calls = m_director->rules().voiceShot; // face views are the shots a voice calls
	// Face views, grouped by the camera they are cut from.
	QHash<obs_source_t *, QList<int>> byCamera;
	for (int i = 0; i < shots.size(); ++i) {
		const Shot &s = shots[i];
		if (s.input && s.layout.kind == "single" && s.layout.zoom > 1.01 && !calls.key(s.name).isEmpty())
			byCamera[s.input].append(i);
	}
	int moved = 0;
	for (auto it = byCamera.cbegin(); it != byCamera.cend(); ++it) {
		obs_source_t *cam = it.key();
		const uint32_t sw = obs_source_get_width(cam), sh = obs_source_get_height(cam);
		if (!sw || !sh)
			continue;
		const uint32_t w = 640, h = std::max<uint32_t>(2, uint32_t(640.0 * sh / sw));
		const QImage img = m_engine->grabSource(cam, w, h, true);
		if (img.isNull())
			continue;
		const QVector<QRectF> faces = facefind::faces(img);
		if (faces.isEmpty())
			continue;
		// Each face goes to at most one view: the nearest pairs first.
		struct Pair { double d; int shot; int face; };
		QList<Pair> pairs;
		for (int shot : it.value()) {
			const Shot &s = shots[shot];
			const QPointF at = m_target.value(s.name, QPointF(s.layout.cx, s.layout.cy));
			for (int f = 0; f < faces.size(); ++f) {
				const QPointF c = faces[f].center();
				const double dx = c.x() - at.x(), dy = c.y() - at.y();
				// A person moves little in half a second: further away is someone else.
				if (std::abs(dx) < 0.5 / s.layout.zoom && std::abs(dy) < 0.6 / s.layout.zoom)
					pairs.append({std::hypot(dx, dy), shot, f});
			}
		}
		std::sort(pairs.begin(), pairs.end(), [](const Pair &a, const Pair &b) { return a.d < b.d; });
		QList<int> usedShots, usedFaces;
		for (const Pair &p : pairs) {
			if (usedShots.contains(p.shot) || usedFaces.contains(p.face))
				continue;
			usedShots << p.shot;
			usedFaces << p.face;
			const Shot &s = shots[p.shot];
			const QPointF c = faces[p.face].center();
			// Smooth the face position, then move the frame only past a dead zone.
			QPointF t = m_target.value(s.name, QPointF(s.layout.cx, s.layout.cy));
			t = t + (c - t) * 0.5;
			m_target[s.name] = t;
			const double dead = 0.025 / s.layout.zoom * 2;
			const double dx = t.x() - s.layout.cx, dy = t.y() - s.layout.cy;
			if (std::abs(dx) < dead && std::abs(dy) < dead)
				continue;
			m_studio->followView(p.shot, s.layout.cx + dx * 0.6, s.layout.cy + dy * 0.6);
			++moved;
		}
	}
	return moved;
}
