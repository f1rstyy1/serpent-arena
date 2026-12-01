/**
 * @file log.h
 * @brief Minimal thread-safe leveled logger writing to stderr.
 *
 * The SA_LOG_* macros capture the call site via __FILE__/__LINE__ so that
 * every message can be traced back to the code that emitted it.
 */
#ifndef SA_COMMON_LOG_H
#define SA_COMMON_LOG_H

typedef enum sa_log_level {
    SA_LOG_LEVEL_DEBUG = 0,
    SA_LOG_LEVEL_INFO,
    SA_LOG_LEVEL_WARN,
    SA_LOG_LEVEL_ERROR,
    SA_LOG_LEVEL_OFF
} sa_log_level;

/** Messages below @p level are discarded. Safe to call from any thread. */
void sa_log_set_level(sa_log_level level);
sa_log_level sa_log_get_level(void);

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 4, 5)))
#endif
void sa_log_write(sa_log_level level, const char *file, int line, const char *fmt, ...);

#define SA_LOG_DEBUG(...) sa_log_write(SA_LOG_LEVEL_DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define SA_LOG_INFO(...) sa_log_write(SA_LOG_LEVEL_INFO, __FILE__, __LINE__, __VA_ARGS__)
#define SA_LOG_WARN(...) sa_log_write(SA_LOG_LEVEL_WARN, __FILE__, __LINE__, __VA_ARGS__)
#define SA_LOG_ERROR(...) sa_log_write(SA_LOG_LEVEL_ERROR, __FILE__, __LINE__, __VA_ARGS__)

#endif /* SA_COMMON_LOG_H */
