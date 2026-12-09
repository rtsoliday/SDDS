#include "mdb.h"
#include "mdb_thread.h"
#include "time_utils.h"
#if defined(_MSC_VER)
#include <windows.h>
#endif

#if !(defined(_MSC_VER) || defined(LINUX) || defined(SOLARIS) || defined(__APPLE__) || defined(__MACH__) || defined(__unix__) || defined(__CYGWIN__))
static MDB_THREAD_LOCK localtime_lock = MDB_THREAD_LOCK_INITIALIZER;
#endif

int mdb_localtime_copy(const time_t *when, struct tm *result) {
  if (!when || !result)
    return 0;

#if defined(_MSC_VER)
  if (localtime_s(result, when) == 0)
    return 1;
  /* The Microsoft CRT rejects negative epoch times. Win32 calendar conversion
     supports the pre-1970 dates used by historical data and plot axes. */
  if (*when < 0 && *when >= -11644473600LL) {
    ULARGE_INTEGER ticks, yearStart;
    FILETIME fileTime, firstDay;
    SYSTEMTIME utc, local, january;
    ticks.QuadPart = (ULONGLONG)(*when + 11644473600LL) * 10000000ULL;
    fileTime.dwLowDateTime = ticks.LowPart;
    fileTime.dwHighDateTime = ticks.HighPart;
    if (!FileTimeToSystemTime(&fileTime, &utc) ||
        !SystemTimeToTzSpecificLocalTime(NULL, &utc, &local))
      return 0;
    memset(result, 0, sizeof(*result));
    result->tm_year = local.wYear - 1900;
    result->tm_mon = local.wMonth - 1;
    result->tm_mday = local.wDay;
    result->tm_hour = local.wHour;
    result->tm_min = local.wMinute;
    result->tm_sec = local.wSecond;
    result->tm_wday = local.wDayOfWeek;
    january = local;
    january.wMonth = january.wDay = 1;
    january.wHour = january.wMinute = january.wSecond = january.wMilliseconds = 0;
    if (!SystemTimeToFileTime(&local, &fileTime) || !SystemTimeToFileTime(&january, &firstDay))
      return 0;
    ticks.LowPart = fileTime.dwLowDateTime;
    ticks.HighPart = fileTime.dwHighDateTime;
    yearStart.LowPart = firstDay.dwLowDateTime;
    yearStart.HighPart = firstDay.dwHighDateTime;
    result->tm_yday = (int)((ticks.QuadPart - yearStart.QuadPart) / 864000000000ULL);
    result->tm_isdst = -1;
    return 1;
  }
  return 0;
#elif defined(LINUX) || defined(SOLARIS) || defined(__APPLE__) || defined(__MACH__) || defined(__unix__) || defined(__CYGWIN__)
  return localtime_r(when, result) != NULL;
#else
  {
    struct tm *temporary;
    int status;

    /* Last resort for platforms without reentrant localtime APIs. */
    mdb_thread_lock(&localtime_lock);
    temporary = localtime(when);
    status = temporary != NULL;
    if (status)
      *result = *temporary;
    mdb_thread_unlock(&localtime_lock);
    return status;
  }
#endif
}

time_t mdb_mktime(struct tm *value) {
#if defined(_MSC_VER)
  struct tm normalized = *value;
  time_t epoch = mktime(&normalized);
  if (epoch == (time_t)-1 && value->tm_year < 70) {
    SYSTEMTIME local = {0}, utc;
    FILETIME fileTime;
    ULARGE_INTEGER ticks;
    int year = value->tm_year + 1900, month = value->tm_mon;
    year += month / 12;
    month %= 12;
    if (month < 0) { month += 12; year--; }
    if (year < 1601 || year > 30000)
      return (time_t)-1;
    local.wYear = (WORD)year;
    local.wMonth = (WORD)(month + 1);
    local.wDay = 1;
    if (!SystemTimeToFileTime(&local, &fileTime))
      return (time_t)-1;
    ticks.LowPart = fileTime.dwLowDateTime;
    ticks.HighPart = fileTime.dwHighDateTime;
    ticks.QuadPart += ((LONGLONG)(value->tm_mday - 1) * 86400 +
                      value->tm_hour * 3600LL + value->tm_min * 60LL + value->tm_sec) * 10000000LL;
    fileTime.dwLowDateTime = ticks.LowPart;
    fileTime.dwHighDateTime = ticks.HighPart;
    if (!FileTimeToSystemTime(&fileTime, &local) ||
        !TzSpecificLocalTimeToSystemTime(NULL, &local, &utc) ||
        !SystemTimeToFileTime(&utc, &fileTime))
      return (time_t)-1;
    ticks.LowPart = fileTime.dwLowDateTime;
    ticks.HighPart = fileTime.dwHighDateTime;
    epoch = (time_t)(ticks.QuadPart / 10000000ULL) - 11644473600LL;
    if (!mdb_localtime_copy(&epoch, &normalized))
      return (time_t)-1;
  }
  *value = normalized;
  return epoch;
#else
  return mktime(value);
#endif
}
