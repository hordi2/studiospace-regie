#pragma once
#include <QString>

// Languages of the interface: French (the reference), English and Spanish.
// The French text is the key; a missing translation shows the French text.
namespace i18n {
void setLanguage(const QString &code); // "fr", "en", "es"
QString language();
QString t(const char *french);
}

inline QString T(const char *french)
{
	return i18n::t(french);
}

// For French texts that come from data (status lines, preset names).
inline QString T(const QString &french)
{
	return i18n::t(french.toUtf8().constData());
}
