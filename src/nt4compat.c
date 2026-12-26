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
