/*
 * VERSION.dll compatibility carrier for Xiaomi PC Manager 6.0.0.39.
 *
 * The installer statically imports VERSION.dll, so Windows loads this module
 * at process start. The unchanged legacy DLL in xpm_core.dll supplies the
 * inline-hook engine and the CurrentBuildNumber hook. This module replaces
 * the legacy WMI post-handler and returns consistent Xiaomi hardware values.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>
#include <wchar.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef XPM_DEBUG_LOG
#include <stdio.h>
#endif

/* xpm_core.dll is the untouched, renamed 4.5.0 wtsapi32.dll. */
#define CORE_DLL_NAME L"xpm_core.dll"

/* qword_180008538 in the legacy image: pointer to its CWbemObject::Get trampoline. */
#define CORE_TRAMPOLINE_SLOT_RVA ((uintptr_t)0x8538)

/*
 * GetPCModel() returns Win32_ComputerSystem.Model only when
 * Win32_BaseBoard.Product does not start with "TM". TM2425 passes the model
 * whitelist; the non-TM baseboard value keeps the cached hardware model out
 * of the installer's driver-specific MatchProductModel lists.
 */
#define FAKE_MODEL L"TM2425"
#define FAKE_BASEBOARD_PRODUCT L"TIMI-PC"
#define CORE_LEGACY_HANDLER_RVA ((uintptr_t)0x30F4)

extern int init_version_forwarders(void);
#ifdef XPM_DEBUG_LOG
extern int install_debug_probes(HMODULE core);
#endif

typedef HRESULT (WINAPI *WbemObjectGetFn)(
    void *self,
    const wchar_t *property_name,
    long flags,
    VARIANT *result,
    long *status,
    long *unused);

static WbemObjectGetFn g_real_get;
static HMODULE g_core;

#ifdef XPM_DEBUG_LOG
void debug_log(const char *message, HRESULT hr, const wchar_t *value)
{
    const wchar_t *path = L"C:\\ProgramData\\xpm_wtsapi_debug.log";

    char utf8[512] = "";
    if (value != NULL) {
        WideCharToMultiByte(CP_UTF8, 0, value, -1, utf8, (int)sizeof(utf8), NULL, NULL);
    }

    char line[1200];
    int length = _snprintf(
        line, sizeof(line),
        "[xpm] pid=%lu tid=%lu %s hr=0x%08lX value=[%s]\r\n",
        (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId(),
        message, (unsigned long)hr, utf8);
    if (length <= 0)
        return;
    if (length >= (int)sizeof(line))
        length = (int)sizeof(line) - 1;

    HANDLE file = CreateFileW(
        path, FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, line, (DWORD)length, &written, NULL);
        CloseHandle(file);
    }
}

static void debug_stack(const char *message)
{
    void *frames[24];
    USHORT count = RtlCaptureStackBackTrace(0, 24, frames, NULL);
    uintptr_t main_base = (uintptr_t)GetModuleHandleW(NULL);
    char line[1800];
    int length = _snprintf(
        line, sizeof(line), "[xpm] pid=%lu tid=%lu %s frames=%u",
        (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId(),
        message, (unsigned)count);
    if (length < 0)
        return;

    for (USHORT i = 0; i < count && length < (int)sizeof(line) - 80; ++i) {
        uintptr_t address = (uintptr_t)frames[i];
        if (address >= main_base && address < main_base + 0xBA8000) {
            length += _snprintf(
                line + length, sizeof(line) - (size_t)length,
                " [%u]=main+0x%lx", (unsigned)i,
                (unsigned long)(address - main_base));
        } else {
            length += _snprintf(
                line + length, sizeof(line) - (size_t)length,
                " [%u]=%p", (unsigned)i, frames[i]);
        }
    }
    if (length < 0 || length >= (int)sizeof(line) - 2)
        length = (int)sizeof(line) - 3;
    line[length++] = '\r';
    line[length++] = '\n';

    HANDLE file = CreateFileW(
        L"C:\\ProgramData\\xpm_wtsapi_debug.log", FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, line, (DWORD)length, &written, NULL);
        CloseHandle(file);
    }
}
#endif

static int equals(const wchar_t *a, const wchar_t *b)
{
    return a != NULL && b != NULL && wcscmp(a, b) == 0;
}

static void replace_bstr(VARIANT *result, const wchar_t *replacement)
{
    BSTR value = SysAllocString(replacement);
    if (value == NULL)
        return;
    SysFreeString(result->bstrVal);
    result->bstrVal = value;
#ifdef XPM_DEBUG_LOG
    debug_log("WMI spoof applied", S_OK, value);
#endif
}

static void spoof_tracked_property(void *self, const wchar_t *property_name, VARIANT *result)
{
    const wchar_t *replacement = NULL;
    VARIANT class_name;
    VariantInit(&class_name);

    HRESULT class_hr = g_real_get(self, L"__CLASS", 0, &class_name, NULL, NULL);
    if (FAILED(class_hr) || class_name.vt != VT_BSTR || class_name.bstrVal == NULL)
        goto done;

#ifdef XPM_DEBUG_LOG
    debug_log("property class", class_hr, class_name.bstrVal);
#endif
    if (equals(class_name.bstrVal, L"Win32_BaseBoard")) {
        if (equals(property_name, L"Product"))
            replacement = FAKE_BASEBOARD_PRODUCT;
        else if (equals(property_name, L"Manufacturer"))
            replacement = L"TIMI";
    } else if (equals(class_name.bstrVal, L"Win32_ComputerSystem")) {
        if (equals(property_name, L"Model"))
            replacement = FAKE_MODEL;
        else if (equals(property_name, L"Manufacturer"))
            replacement = L"TIMI";
    }

    if (replacement != NULL)
        replace_bstr(result, replacement);

done:
    VariantClear(&class_name);
}

/*
 * The legacy hook calls this function where it previously called the
 * trampoline at g_real_get. The legacy post-handler is patched out, so this
 * function is the only place that changes WMI values.
 */
static HRESULT WINAPI WbemGetWithModelSpoof(
    void *self,
    const wchar_t *property_name,
    long flags,
    VARIANT *result,
    long *status,
    long *unused)
{
    HRESULT hr = g_real_get(self, property_name, flags, result, status, unused);

#ifdef XPM_DEBUG_LOG
    if (equals(property_name, L"Model") || equals(property_name, L"Manufacturer") ||
        equals(property_name, L"Product")) {
        debug_log("WMI Get returned", hr,
                  result != NULL && result->vt == VT_BSTR ? result->bstrVal : L"<not BSTR>");
        debug_stack("WMI Get stack");
    }
#endif

    if (SUCCEEDED(hr) && result != NULL && result->vt == VT_BSTR &&
        result->bstrVal != NULL &&
        (equals(property_name, L"Model") || equals(property_name, L"Manufacturer") ||
         equals(property_name, L"Product")))
        spoof_tracked_property(self, property_name, result);

    return hr;
}

static int load_core(HMODULE self)
{
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(self, path, (DWORD)(sizeof(path) / sizeof(path[0])));
    if (length == 0 || length >= (DWORD)(sizeof(path) / sizeof(path[0])))
        return 0;

    wchar_t *slash = wcsrchr(path, L'\\');
    wchar_t *forward_slash = wcsrchr(path, L'/');
    if (forward_slash != NULL && (slash == NULL || forward_slash > slash))
        slash = forward_slash;
    if (slash == NULL)
        return 0;

    size_t directory_length = (size_t)(slash - path + 1);
    const size_t suffix_length = (sizeof(CORE_DLL_NAME) / sizeof(CORE_DLL_NAME[0])) - 1;
    if (directory_length + suffix_length + 1 >
        sizeof(path) / sizeof(path[0]))
        return 0;

    memcpy(path + directory_length, CORE_DLL_NAME, (suffix_length + 1) * sizeof(wchar_t));
    g_core = LoadLibraryW(path);
#ifdef XPM_DEBUG_LOG
    debug_log("load_core", g_core != NULL ? S_OK : HRESULT_FROM_WIN32(GetLastError()), path);
#endif
    return g_core != NULL;
}

static int attach_model_spoof(void)
{
    uintptr_t slot_address = (uintptr_t)g_core + CORE_TRAMPOLINE_SLOT_RVA;
    WbemObjectGetFn *slot = (WbemObjectGetFn *)slot_address;
    WbemObjectGetFn original = *slot;

    if (original == NULL || original == WbemGetWithModelSpoof) {
#ifdef XPM_DEBUG_LOG
        debug_log("attach rejected", E_FAIL, L"null or already patched");
#endif
        return 0;
    }

    /* Sanity check: the saved target must not point back into the core image. */
    uintptr_t module_start = (uintptr_t)g_core;
    uintptr_t module_end = module_start + 0xC000; /* legacy SizeOfImage */
    if ((uintptr_t)original >= module_start && (uintptr_t)original < module_end) {
#ifdef XPM_DEBUG_LOG
        debug_log("attach rejected", E_FAIL, L"original points into core");
#endif
        return 0;
    }

    g_real_get = original;
    MemoryBarrier();
    *slot = WbemGetWithModelSpoof;
    MemoryBarrier();

    /*
     * The legacy callback would overwrite BaseBoard.Product with TM2111 after
     * this wrapper returns. All legacy fakes now live in the wrapper, so make
     * the old post-call handler a no-op. The registry hook is separate.
     */
    unsigned char *legacy_handler = (unsigned char *)g_core + CORE_LEGACY_HANDLER_RVA;
    if (*legacy_handler != 0x4D)
        return 0;
    DWORD old_protect = 0;
    if (!VirtualProtect(legacy_handler, 1, PAGE_EXECUTE_READWRITE, &old_protect))
        return 0;
    *legacy_handler = 0xC3; /* ret */
    FlushInstructionCache(GetCurrentProcess(), legacy_handler, 1);
    VirtualProtect(legacy_handler, 1, old_protect, &old_protect);
#ifdef XPM_DEBUG_LOG
    debug_log("attach ok; legacy post-handler disabled", S_OK, NULL);
#endif
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;

    if (reason == DLL_PROCESS_ATTACH) {
#ifdef XPM_DEBUG_LOG
        debug_log("DllMain attach", S_OK, NULL);
#endif
        DisableThreadLibraryCalls(instance);
        if (!load_core(instance) || !attach_model_spoof())
            return FALSE;
        if (!init_version_forwarders())
            return FALSE;
#ifdef XPM_DEBUG_LOG
        install_debug_probes(g_core);
#endif
    }
    return TRUE;
}
