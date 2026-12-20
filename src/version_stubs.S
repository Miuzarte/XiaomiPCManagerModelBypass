.text

.globl GetFileVersionInfoA
GetFileVersionInfoA:
    jmp *g_version_exports+0(%rip)

.globl GetFileVersionInfoByHandle
GetFileVersionInfoByHandle:
    jmp *g_version_exports+8(%rip)

.globl GetFileVersionInfoExA
GetFileVersionInfoExA:
    jmp *g_version_exports+16(%rip)

.globl GetFileVersionInfoExW
GetFileVersionInfoExW:
    jmp *g_version_exports+24(%rip)

.globl GetFileVersionInfoSizeA
GetFileVersionInfoSizeA:
    jmp *g_version_exports+32(%rip)

.globl GetFileVersionInfoSizeExA
GetFileVersionInfoSizeExA:
    jmp *g_version_exports+40(%rip)

.globl GetFileVersionInfoSizeExW
GetFileVersionInfoSizeExW:
    jmp *g_version_exports+48(%rip)

.globl GetFileVersionInfoSizeW
GetFileVersionInfoSizeW:
    jmp *g_version_exports+56(%rip)

.globl GetFileVersionInfoW
GetFileVersionInfoW:
    jmp *g_version_exports+64(%rip)

.globl VerFindFileA
VerFindFileA:
    jmp *g_version_exports+72(%rip)

.globl VerFindFileW
VerFindFileW:
    jmp *g_version_exports+80(%rip)

.globl VerInstallFileA
VerInstallFileA:
    jmp *g_version_exports+88(%rip)

.globl VerInstallFileW
VerInstallFileW:
    jmp *g_version_exports+96(%rip)

.globl VerLanguageNameA
VerLanguageNameA:
    jmp *g_version_exports+104(%rip)

.globl VerLanguageNameW
VerLanguageNameW:
    jmp *g_version_exports+112(%rip)

.globl VerQueryValueA
VerQueryValueA:
    jmp *g_version_exports+120(%rip)

.globl VerQueryValueW
VerQueryValueW:
    jmp *g_version_exports+128(%rip)
