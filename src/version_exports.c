/*
 * Export surface of the carrier VERSION.dll.
 *
 * The installer statically imports three version APIs, so Windows loads this
 * module from the installer directory at process start. The legacy hook
 * therefore runs before the compatibility check. Calls are forwarded to a
 * second, explicitly loaded System32\version.dll image through this table.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#include <stdint.h>

#ifdef XPM_DEBUG_LOG
void debug_log(const char *message, HRESULT hr, const wchar_t *value);
#endif

FARPROC g_version_exports[17];

static const char *const g_version_names[17] = {
    "GetFileVersionInfoA",
    "GetFileVersionInfoByHandle",
    "GetFileVersionInfoExA",
    "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA",
    "GetFileVersionInfoSizeExA",
    "GetFileVersionInfoSizeExW",
    "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW",
    "VerFindFileA",
    "VerFindFileW",
    "VerInstallFileA",
    "VerInstallFileW",
    "VerLanguageNameA",
    "VerLanguageNameW",
    "VerQueryValueA",
    "VerQueryValueW",
};

int init_version_forwarders(void)
{
    wchar_t path[MAX_PATH];
    UINT length = GetSystemDirectoryW(path, (UINT)(sizeof(path) / sizeof(path[0])));
    static const wchar_t suffix[] = L"\\version.dll";
    const UINT suffix_length = (UINT)(sizeof(suffix) / sizeof(suffix[0]));

    if (length == 0 || length + suffix_length > (UINT)(sizeof(path) / sizeof(path[0])))
        return 0;
    memcpy(path + length, suffix, suffix_length * sizeof(wchar_t));

    HMODULE real_version = LoadLibraryW(path);
#ifdef XPM_DEBUG_LOG
    debug_log("load real VERSION.dll", real_version != NULL ? S_OK : HRESULT_FROM_WIN32(GetLastError()), path);
#endif
    if (real_version == NULL)
        return 0;

    for (int i = 0; i < 17; ++i) {
        g_version_exports[i] = GetProcAddress(real_version, g_version_names[i]);
#ifdef XPM_DEBUG_LOG
        if (g_version_exports[i] == NULL)
            debug_log("missing VERSION export", E_FAIL, NULL);
#endif
        if (g_version_exports[i] == NULL)
            return 0;
    }

#ifdef XPM_DEBUG_LOG
    debug_log("VERSION forwarders ready", S_OK, path);
#endif
    return 1;
}
