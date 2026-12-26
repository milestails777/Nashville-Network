#!/bin/sh
# Fails if the exe imports something known to be absent from NT 4.0.
F=${1:-dist/ntbrowser.exe}; [ -f "$F" ] || { echo "no such file: $F"; exit 1; }
BAD=$(i686-w64-mingw32-objdump -p "$F" | grep -Ew 'InitializeConditionVariable|SleepConditionVariableCS|WakeConditionVariable|WakeAllConditionVariable|GetThreadId|_snprintf_s|_vsnprintf_s|vsnprintf_s|_lock|_unlock|AddVectoredExceptionHandler|GetTickCount64|InitializeSRWLock|getaddrinfo|freeaddrinfo|BCryptGenRandom|bcrypt.dll|gmtime_s|_gmtime64_s|_fstat64|_time64|_aligned_malloc')
if [ -n "$BAD" ]; then echo "NOT NT4-safe:"; echo "$BAD"; exit 1; fi
echo "import check passed"
