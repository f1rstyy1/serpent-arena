/**
 * @file status.h
 * @brief Project-wide status codes.
 *
 * Every fallible function in Serpent Arena returns an ::sa_status. Using one
 * error vocabulary for the whole code base keeps interfaces uniform and lets
 * callers propagate errors without translating between ad-hoc conventions
 * (-1, NULL, errno, ...).
 */
#ifndef SA_COMMON_STATUS_H
#define SA_COMMON_STATUS_H

/** Warn when the caller ignores a returned status (GCC/Clang only). */
#if defined(__GNUC__) || defined(__clang__)
#define SA_NODISCARD __attribute__((warn_unused_result))
#else
#define SA_NODISCARD
#endif

/**
 * Deliberately discards a status (best-effort calls such as a goodbye message
 * on a connection we are closing anyway). A plain `(void)` cast does not
 * silence GCC's warn_unused_result, and the macro also documents intent.
 */
#define SA_IGNORE(expr)                     \
    do {                                    \
        const sa_status sa_ignored_ = (expr); \
        (void)sa_ignored_;                  \
    } while (0)

/** Result of a fallible operation. ::SA_OK is always zero. */
typedef enum sa_status {
    SA_OK = 0,           /**< Success. */
    SA_ERR_INVALID_ARG,  /**< A caller-supplied argument is out of range. */
    SA_ERR_FULL,         /**< A fixed-capacity container is full. */
    SA_ERR_NOT_FOUND,    /**< The requested entity does not exist. */
    SA_ERR_PROTOCOL,     /**< Peer sent malformed or unexpected data. */
    SA_ERR_VERSION,      /**< Peer speaks a different protocol version. */
    SA_ERR_TOO_LARGE,    /**< Data does not fit into the destination. */
    SA_ERR_IO,           /**< Operating-system level I/O failure. */
    SA_ERR_CLOSED,       /**< The peer closed the connection. */
    SA_ERR_TIMEOUT,      /**< The operation did not finish in time. */
    SA_ERR_REJECTED,     /**< The server refused the connection. */
    SA_ERR_RESOLVE,      /**< Host name could not be resolved. */
    SA_ERR_REFUSED,      /**< Nobody is listening on that address/port. */
    SA_ERR_INTERRUPTED,  /**< A signal (e.g. Ctrl-C) interrupted the wait. */
    SA_ERR_RESOURCE      /**< Out of memory / threads / descriptors. */
} sa_status;

/** Human-readable, static description of @p status (never NULL). */
const char *sa_status_str(sa_status status);

#endif /* SA_COMMON_STATUS_H */
