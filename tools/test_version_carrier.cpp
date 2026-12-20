#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winver.h>
#include <vector>
#include <cstdio>

int main()
{
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    const wchar_t *versioned_file = L"C:\\Windows\\System32\\version.dll";
    if (GetFileAttributesW(L"C:\\Temp\\xpm6test\\XiaomiPCManager_dev_6.0.0.39.exe") != INVALID_FILE_ATTRIBUTES)
        versioned_file = L"C:\\Temp\\xpm6test\\XiaomiPCManager_dev_6.0.0.39.exe";

    HMODULE carrier = GetModuleHandleW(L"VERSION.dll");
    wchar_t carrier_path[MAX_PATH] = L"";
    if (carrier != nullptr)
        GetModuleFileNameW(carrier, carrier_path, MAX_PATH);
    wprintf(L"VERSION module=[%ls] handle=%p\n", carrier_path, (void *)carrier);

    HMODULE core = GetModuleHandleW(L"xpm_core.dll");
    wprintf(L"xpm_core handle=%p\n", (void *)core);

    DWORD ignored = 0;
    DWORD size = GetFileVersionInfoSizeW(versioned_file, &ignored);
    wprintf(L"GetFileVersionInfoSizeW([%ls])=%lu\n", versioned_file, (unsigned long)size);
    if (size == 0 || size > 16 * 1024 * 1024)
        return 3;

    std::vector<unsigned char> data(size);
    BOOL ok = GetFileVersionInfoW(versioned_file, 0, size, data.data());
    wprintf(L"GetFileVersionInfoW=%d\n", (int)ok);
    if (!ok)
        return 4;

    void *fixed = nullptr;
    UINT fixed_size = 0;
    ok = VerQueryValueW(data.data(), L"\\", &fixed, &fixed_size);
    wprintf(L"VerQueryValueW=%d fixed_size=%u", (int)ok, fixed_size);
    if (ok && fixed != nullptr && fixed_size >= sizeof(VS_FIXEDFILEINFO)) {
        VS_FIXEDFILEINFO *info = (VS_FIXEDFILEINFO *)fixed;
        wprintf(L" signature=0x%08lx version=%u.%u.%u.%u",
                (unsigned long)info->dwSignature,
                HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
    }
    wprintf(L"\n");

    wchar_t language_name[64] = L"";
    DWORD language_length = VerLanguageNameW(0x0804, language_name, 64);
    wprintf(L"VerLanguageNameW(0x0804)=[%ls] length=%lu\n", language_name, (unsigned long)language_length);

    HKEY key = nullptr;
    LONG reg = RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                            "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                            0, KEY_READ, &key);
    char build[64] = {0};
    DWORD build_size = sizeof(build);
    reg = RegQueryValueExA(key, "CurrentBuildNumber", nullptr, nullptr,
                           (LPBYTE)build, &build_size);
    wprintf(L"Registry CurrentBuildNumber status=%ld value=[%hs]\n", reg, build);
    if (key != nullptr)
        RegCloseKey(key);

    return (carrier != nullptr && core != nullptr && ok) ? 0 : 5;
}
