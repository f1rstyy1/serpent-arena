/**
 * @file args.h
 * @brief Strict parsing of numeric command-line arguments.
 *
 * atoi() silently turns "abc" into 0 and "99999" into an overflowing int.
 * These helpers reject anything that is not a complete, in-range decimal
 * number so bad input is reported instead of producing surprising behaviour.
 */
#ifndef SA_COMMON_ARGS_H
#define SA_COMMON_ARGS_H

#include "common/status.h"

#include <stdint.h>

/**
 * Parses @p text as an unsigned decimal integer within [@p min, @p max].
 * @return SA_OK and stores the value in @p out, or SA_ERR_INVALID_ARG
 *         (on failure @p out is left untouched).
 */
SA_NODISCARD sa_status sa_parse_ulong(const char *text, unsigned long min, unsigned long max,
                                      unsigned long *out);

/** Convenience wrapper for TCP ports (1..65535). */
SA_NODISCARD sa_status sa_parse_port(const char *text, uint16_t *out);

#endif /* SA_COMMON_ARGS_H */
