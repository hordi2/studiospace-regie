#include "i18n.h"
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
QString g_lang = "fr";
QHash<QString, QString> g_table;
}

namespace i18n {

void setLanguage(const QString &code)
{
	g_lang = code;
	g_table.clear();
	if (code == "fr")
		return;
	QFile f(":/i18n/traductions.json");
	if (!f.open(QIODevice::ReadOnly))
		return;
	const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
	for (auto it = root.begin(); it != root.end(); ++it) {
		const QString tr = it.value().toObject().value(code).toString();
		if (!tr.isEmpty())
			g_table.insert(it.key(), tr);
	}
}

QString language()
{
	return g_lang;
}

QString t(const char *french)
{
	const QString key = QString::fromUtf8(french);
	if (g_table.isEmpty())
		return key;
	return g_table.value(key, key);
}

} // namespace i18n
