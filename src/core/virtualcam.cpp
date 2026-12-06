#include "virtualcam.h"
#include "ui/i18n.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace virtualcam {
namespace {
obs_output_t *g_out = nullptr;

#ifdef _WIN32
// CLSID OBS gives its camera (VIRTUALCAM_GUID of OBS' build presets).
const wchar_t *kClsidKey = L"CLSID\\{A3FCE0F5-3493-419F-958A-ABA1250EC20B}";

bool registered()
{
	HKEY key;
	if (RegOpenKeyExW(HKEY_CLASSES_ROOT, kClsidKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
		return false;
	RegCloseKey(key);
	return true;
}

QString modulePath(const char *name)
{
	const QDir app(QCoreApplication::applicationDirPath());
	for (const QString &rel : {QString("data/obs-plugins/win-dshow/%1").arg(name), QString(name)}) {
		const QString p = app.filePath(rel);
		if (QFileInfo::exists(p))
			return QDir::toNativeSeparators(p);
	}
	return {};
}

bool regsvr(const QString &dll)
{
	const QString args = QString("/s \"%1\"").arg(dll);
	SHELLEXECUTEINFOW sei = {sizeof(sei)};
	sei.fMask = SEE_MASK_NOCLOSEPROCESS;
	sei.lpVerb = L"runas"; // administrator prompt
	sei.lpFile = L"regsvr32.exe";
	sei.lpParameters = reinterpret_cast<const wchar_t *>(args.utf16());
	sei.nShow = SW_HIDE;
	if (!ShellExecuteExW(&sei) || !sei.hProcess)
		return false;
	WaitForSingleObject(sei.hProcess, 30000);
	DWORD code = 1;
	GetExitCodeProcess(sei.hProcess, &code);
	CloseHandle(sei.hProcess);
	return code == 0;
}
#endif
} // namespace

bool available(QString *why)
{
#ifdef __APPLE__
	if (why)
		*why = T("Sur Mac, la caméra virtuelle demande une signature Apple (compte développeur). "
			 "Elle sera ajoutée avec la version signée.");
	return false;
#else
	const char *id;
	for (size_t i = 0; obs_enum_output_types(i, &id); ++i)
		if (strcmp(id, "virtualcam_output") == 0)
			return true;
	if (why)
		*why = T("Le module de caméra virtuelle n'est pas dans cette version.");
	return false;
#endif
}

bool ensureInstalled(QString *why)
{
#ifdef _WIN32
	if (registered())
		return true;
	const QString dll64 = modulePath("obs-virtualcam-module64.dll");
	if (dll64.isEmpty()) {
		if (why)
			*why = T("Fichier de la caméra virtuelle introuvable.");
		return false;
	}
	bool ok = regsvr(dll64);
	const QString dll32 = modulePath("obs-virtualcam-module32.dll");
	if (!dll32.isEmpty())
		regsvr(dll32); // for 32-bit apps (older Zoom, Skype)
	if (!ok || !registered()) {
		if (why)
			*why = T("Installation refusée. Acceptez la demande de Windows (administrateur) puis réessayez.");
		return false;
	}
	return true;
#else
	(void)why;
	return true;
#endif
}

bool start(QString *why)
{
	if (g_out && obs_output_active(g_out))
		return true;
	if (!available(why) || !ensureInstalled(why))
		return false;
	if (!g_out)
		g_out = obs_output_create("virtualcam_output", "StudioSpace caméra virtuelle", nullptr, nullptr);
	if (!g_out) {
		if (why)
			*why = T("La caméra virtuelle n'a pas pu être créée.");
		return false;
	}
	obs_output_set_media(g_out, obs_get_video(), obs_get_audio());
	if (!obs_output_start(g_out)) {
		if (why) {
			const char *e = obs_output_get_last_error(g_out);
			*why = e && *e ? QString::fromUtf8(e) : T("La caméra virtuelle n'a pas démarré.");
		}
		return false;
	}
	return true;
}

void stop()
{
	if (g_out && obs_output_active(g_out))
		obs_output_stop(g_out);
}

bool active()
{
	return g_out && obs_output_active(g_out);
}
} // namespace virtualcam
