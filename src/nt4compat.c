/* Local replacements for imports that NT 4.0's system DLLs do not export.
   Defining the __imp__ symbols stops the linker from importing them. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#define IMP(name, sym, fn) void *name __asm__(sym) = (void *)fn

/* Condition variables (Vista+): only reachable through libstdc++ static guards,
   which this build disables, so polling is sufficient. */
static void WINAPI cv_noop(void *cv) { *(void **)cv = 0; }
static BOOL WINAPI cv_sleep(void *cv, CRITICAL_SECTION *cs, DWORD ms) {
    (void)cv; (void)ms; LeaveCriticalSection(cs); Sleep(1); EnterCriticalSection(cs); return TRUE;
}
static DWORD WINAPI get_thread_id(HANDLE h) { (void)h; return 0; }
IMP(i_cvi, "__imp__InitializeConditionVariable@4", cv_noop);
IMP(i_cvw, "__imp__WakeConditionVariable@4", cv_noop);
IMP(i_cva, "__imp__WakeAllConditionVariable@4", cv_noop);
IMP(i_cvs, "__imp__SleepConditionVariableCS@12", cv_sleep);
IMP(i_gti, "__imp__GetThreadId@4", get_thread_id);

static volatile LONG tick_lock;
static DWORD tick_last;
static ULONGLONG tick_high;
static ULONGLONG WINAPI compat_tick_count64(void) {
    DWORD now = GetTickCount();
    while (InterlockedExchange(&tick_lock, 1)) Sleep(0);
    if (now < tick_last) tick_high += (ULONGLONG)1 << 32;
    tick_last = now;
    ULONGLONG result = tick_high | now;
    InterlockedExchange(&tick_lock, 0);
    return result;
}
IMP(i_gtc64, "__imp__GetTickCount64@0", compat_tick_count64);

typedef struct {
    DWORD_PTR Mask;
    WORD Group;
    WORD Reserved[3];
} nt4_group_affinity;

static BOOL WINAPI compat_process_group_affinity(HANDLE process, USHORT *count, USHORT *groups) {
    (void)process;
    if (!count) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!groups || *count < 1) {
        *count = 1;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    groups[0] = 0;
    *count = 1;
    return TRUE;
}
static BOOL WINAPI compat_thread_group_affinity(HANDLE thread, nt4_group_affinity *affinity) {
    DWORD_PTR process_mask, system_mask;
    (void)thread;
    if (!affinity || !GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask)) return FALSE;
    affinity->Mask = process_mask;
    affinity->Group = 0;
    affinity->Reserved[0] = affinity->Reserved[1] = affinity->Reserved[2] = 0;
    return TRUE;
}
IMP(i_pga, "__imp__GetProcessGroupAffinity@12", compat_process_group_affinity);
IMP(i_tga, "__imp__GetThreadGroupAffinity@8", compat_thread_group_affinity);

/* "secure" CRT functions missing from the NT4 msvcrt */
int my_vsnprintf_s(char *d, size_t n, size_t count, const char *f, va_list a) __asm__("_vsnprintf_s");
int my_vsnprintf_s(char *d, size_t n, size_t count, const char *f, va_list a) {
    if (!d || !n) return -1;
    size_t max = count < n - 1 ? count : n - 1;
    int r = _vsnprintf(d, max, f, a);
    if (r < 0 || (size_t)r >= max) { d[max] = 0; return -1; }
    d[r] = 0; return r;
}
static int my_snprintf_s(char *d, size_t n, size_t count, const char *f, ...) {
    va_list a; va_start(a, f);
    int r = my_vsnprintf_s(d, n, count, f, a);
    va_end(a); return r;
}
IMP(i_snp, "__imp___snprintf_s", my_snprintf_s);
IMP(i_vsnp1, "__imp___vsnprintf_s", my_vsnprintf_s);
IMP(i_vsnp2, "__imp__vsnprintf_s", my_vsnprintf_s);

/* CRT lock used by atexit */
static CRITICAL_SECTION crt_cs;
static volatile LONG crt_state;
void __cdecl _lock(int n) {
    (void)n;
    if (InterlockedExchange((LONG *)&crt_state, 1) == 0) { InitializeCriticalSection(&crt_cs); crt_state = 2; }
    while (crt_state != 2) Sleep(0);
    EnterCriticalSection(&crt_cs);
}
void __cdecl _unlock(int n) { (void)n; LeaveCriticalSection(&crt_cs); }
IMP(i_lock, "__imp___lock", _lock);
IMP(i_unlock, "__imp___unlock", _unlock);
