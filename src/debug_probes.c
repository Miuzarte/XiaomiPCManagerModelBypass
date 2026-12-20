/*
 * Diagnostic-only probes for the 6.0.0.39 installer validation path.
 * Compiled only into XPM_DEBUG_LOG builds.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <wchar.h>

#ifdef XPM_DEBUG_LOG
void debug_log(const char *message, HRESULT hr, const wchar_t *value);

typedef unsigned int (__fastcall *LegacyInstallFn)(void *target, void *callback, void *trampoline_out);
typedef unsigned int (__fastcall *LegacyEnableFn)(void *target);

typedef unsigned char (WINAPI *BoolCheckFn)(void);
typedef void *(WINAPI *GetPcmModelFn)(void *out);

static BoolCheckFn orig_os_build;
static BoolCheckFn orig_newer_version;
static BoolCheckFn orig_network_type;
static GetPcmModelFn orig_get_model;

static unsigned char WINAPI probe_os_build(void)
{
    unsigned char result = orig_os_build();
    debug_log("PROBE sub_1400BFFF0 os_build", S_OK, result ? L"true" : L"false");
    return result;
}

static unsigned char WINAPI probe_newer_version(void)
{
    unsigned char result = orig_newer_version();
    debug_log("PROBE sub_1400B7F60 newer_version", S_OK, result ? L"true" : L"false");
    return result;
}

static unsigned char WINAPI probe_network_type(void)
{
    unsigned char result = orig_network_type();
    debug_log("PROBE sub_140092BB0 network_type", S_OK, result ? L"true" : L"false");
    return result;
}

static void log_model_string(const char *label, const void *object)
{
    if (object == NULL) {
        debug_log(label, E_FAIL, L"<null>");
        return;
    }

    const wchar_t *data = (const wchar_t *)object;
    size_t length = *(const size_t *)((const unsigned char *)object + 16);
    size_t capacity = *(const size_t *)((const unsigned char *)object + 24);
    if (length > 4095)
        length = 4095;
    if (capacity >= 8)
        data = *(const wchar_t *const *)object;

    wchar_t value[4096];
    memcpy(value, data, length * sizeof(wchar_t));
    value[length] = L'\0';
    debug_log(label, S_OK, value);
}

static void *WINAPI probe_get_model(void *out)
{
    void *result = orig_get_model(out);
    log_model_string("PROBE GetPCModel result", result);
    return result;
}

static int install_one(LegacyInstallFn install, LegacyEnableFn enable, void *target,
                       void *callback, void **trampoline_out, const wchar_t *label)
{
    unsigned int hr = install(target, callback, trampoline_out);
    if (hr != 0) {
        debug_log("PROBE install failed", (HRESULT)hr, label);
        return 0;
    }
    hr = enable(target);
    debug_log("PROBE install/enable", (HRESULT)hr, label);
    return hr == 0;
}

int install_debug_probes(HMODULE core)
{
    if (core == NULL)
        return 0;

    LegacyInstallFn install = (LegacyInstallFn)((unsigned char *)core + 0x17BC);
    LegacyEnableFn enable = (LegacyEnableFn)((unsigned char *)core + 0x1B20);
    HMODULE main_module = GetModuleHandleW(NULL);
    unsigned char *base = (unsigned char *)main_module;
    int ok = 1;

    ok &= install_one(install, enable, base + 0xBFFF0, (void *)probe_os_build,
                      (void **)&orig_os_build, L"sub_1400BFFF0");
    ok &= install_one(install, enable, base + 0xB7F60, (void *)probe_newer_version,
                      (void **)&orig_newer_version, L"sub_1400B7F60");
    ok &= install_one(install, enable, base + 0x92BB0, (void *)probe_network_type,
                      (void **)&orig_network_type, L"sub_140092BB0");
    ok &= install_one(install, enable, base + 0xC4110, (void *)probe_get_model,
                      (void **)&orig_get_model, L"sub_1400C4110");
    return ok;
}
#endif
