#include "moments.h"
#include "ui/i18n.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

void Moments::begin(const QImage &thumb, const QString &folder, int seconds, bool automatic)
{
	Moment m;
	m.when = QDateTime::currentDateTime();
	int n = 1;
	for (const Moment &o : m_list)
		if (o.when.date() == m.when.date())
			++n;
	m.title = automatic ? QString(T("Applaudissements %1")).arg(n) : QString(T("Moment fort %1")).arg(n);
	m.automatic = automatic;
	m.seconds = seconds;
	if (!thumb.isNull()) {
		QDir().mkpath(folder + "/.vignettes");
		m.thumb = folder + "/.vignettes/" + m.when.toString("yyyy-MM-dd HH-mm-ss-zzz") + ".jpg";
		thumb.save(m.thumb, "JPG", 85);
	}
	m_list.prepend(m);
	emit changed();
}

void Moments::fileSaved(const QString &path, bool vertical)
{
	// The newest entry still waiting for this picture, made in the last minute.
	for (Moment &m : m_list) {
		if (m.when.secsTo(QDateTime::currentDateTime()) > 60)
			break;
		QString &slot = vertical ? m.vpath : m.path;
		if (slot.isEmpty()) {
			slot = path;
			emit changed();
			return;
		}
	}
	// Saved without a ★ entry (should not happen): keep it anyway.
	Moment m;
	m.when = QDateTime::currentDateTime();
	m.title = QFileInfo(path).completeBaseName();
	(vertical ? m.vpath : m.path) = path;
	m_list.prepend(m);
	emit changed();
}

void Moments::setTitle(int i, const QString &title)
{
	if (i < 0 || i >= m_list.size())
		return;
	m_list[i].title = title;
	emit changed();
}

void Moments::setSpan(int i, qint64 from, qint64 to)
{
	if (i < 0 || i >= m_list.size())
		return;
	m_list[i].sessionFrom = from;
	m_list[i].sessionTo = to;
}

void Moments::setLines(int i, const QVector<Moment::Line> &lines)
{
	if (i < 0 || i >= m_list.size())
		return;
	m_list[i].lines = lines;
	emit changed();
}

void Moments::remove(int i)
{
	if (i < 0 || i >= m_list.size())
		return;
	m_list.removeAt(i);
	emit changed();
}

bool Moments::save(const QString &path) const
{
	QJsonArray arr;
	for (const Moment &m : m_list) {
		QJsonArray said;
		for (const Moment::Line &l : m.lines)
			said.append(QJsonObject{{"a", l.a}, {"b", l.b}, {"texte", l.text}});
		arr.append(QJsonObject{{"titre", m.title},
				       {"quand", m.when.toString(Qt::ISODate)},
				       {"fichier", m.path},
				       {"vertical", m.vpath},
				       {"vignette", m.thumb},
				       {"secondes", m.seconds},
				       {"auto", m.automatic},
				       {"paroles", said}});
	}
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(QJsonObject{{"version", 1}, {"moments", arr}}).toJson());
	return true;
}

bool Moments::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	m_list.clear();
	for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object()["moments"].toArray()) {
		const QJsonObject o = v.toObject();
		Moment m;
		m.title = o["titre"].toString();
		m.when = QDateTime::fromString(o["quand"].toString(), Qt::ISODate);
		m.path = o["fichier"].toString();
		m.vpath = o["vertical"].toString();
		m.thumb = o["vignette"].toString();
		m.seconds = o["secondes"].toInt(30);
		m.automatic = o["auto"].toBool();
		for (const QJsonValue &l : o["paroles"].toArray()) {
			const QJsonObject j = l.toObject();
			m.lines.push_back({j["a"].toInteger(), j["b"].toInteger(), j["texte"].toString()});
		}
		// A clip whose files were moved or deleted leaves the list.
		if ((!m.path.isEmpty() && QFile::exists(m.path)) || (!m.vpath.isEmpty() && QFile::exists(m.vpath)))
			m_list.push_back(m);
	}
	emit changed();
	return true;
}
