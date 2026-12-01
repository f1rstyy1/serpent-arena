#include "common/log.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static atomic_int g_log_level = SA_LOG_LEVEL_INFO;

void sa_log_set_level(sa_log_level level)
{
    atomic_store(&g_log_level, (int)level);
}

sa_log_level sa_log_get_level(void)
{
    return (sa_log_level)atomic_load(&g_log_level);
}

static const char *level_name(sa_log_level level)
{
    switch (level) {
    case SA_LOG_LEVEL_DEBUG:
        return "DEBUG";
    case SA_LOG_LEVEL_INFO:
        return "INFO ";
    case SA_LOG_LEVEL_WARN:
        return "WARN ";
    case SA_LOG_LEVEL_ERROR:
        return "ERROR";
    case SA_LOG_LEVEL_OFF:
        break;
    }
    return "?????";
}

/* Strip directories so log lines stay short: "src/server/server.c" -> "server.c". */
static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

void sa_log_write(sa_log_level level, const char *file, int line, const char *fmt, ...)
{
    if ((int)level < atomic_load(&g_log_level) || level >= SA_LOG_LEVEL_OFF) {
        return;
    }

    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);

    char stamp[16] = "--:--:--";
    const time_t now = time(NULL);
    struct tm local;
    if (localtime_r(&now, &local) != NULL) {
        strftime(stamp, sizeof stamp, "%H:%M:%S", &local);
    }

    /* A single fprintf call keeps concurrent lines from interleaving
     * (stdio locks the stream for the duration of the call). */
    fprintf(stderr, "%s %s %s:%d: %s\n", stamp, level_name(level), base_name(file), line, message);
}
