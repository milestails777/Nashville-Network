#!/bin/sh
# Fails if the exe imports something known to be absent from NT 4.0.
F=${1:-dist/ntbrowser.exe}; [ -f "$F" ] || { echo "no such file: $F"; exit 1; }
OBJDUMP=${OBJDUMP:-i686-w64-mingw32-objdump}
if ! command -v "$OBJDUMP" >/dev/null 2>&1; then
    OBJDUMP=objdump
fi
command -v "$OBJDUMP" >/dev/null 2>&1 || { echo "no objdump found: set OBJDUMP"; exit 1; }
IMPORTS=$("$OBJDUMP" -p "$F") || { echo "objdump failed: $F"; exit 1; }
BAD=$(printf '%s\n' "$IMPORTS" | grep -Ew 'InitializeConditionVariable|SleepConditionVariableCS|WakeConditionVariable|WakeAllConditionVariable|GetThreadId|_snprintf_s|_vsnprintf_s|vsnprintf_s|_lock|_unlock|AddVectoredExceptionHandler|GetTickCount64|GetProcessGroupAffinity|GetThreadGroupAffinity|InitializeSRWLock|getaddrinfo|freeaddrinfo|BCryptGenRandom|bcrypt.dll|gmtime_s|_gmtime64_s|_fstat64|_time64|_aligned_malloc')
if [ -n "$BAD" ]; then echo "NOT NT4-safe:"; echo "$BAD"; exit 1; fi
echo "import check passed"
