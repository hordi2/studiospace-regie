#pragma once
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QVariant>

// The app's settings (reglages.ini), next to the project files.
namespace appsettings {
inline QString folder()
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	QDir().mkpath(dir);
	return dir;
}
inline QVariant get(const QString &key, const QVariant &fallback = {})
{
	return QSettings(folder() + "/reglages.ini", QSettings::IniFormat).value(key, fallback);
}
inline void set(const QString &key, const QVariant &value)
{
	QSettings(folder() + "/reglages.ini", QSettings::IniFormat).setValue(key, value);
}
}
