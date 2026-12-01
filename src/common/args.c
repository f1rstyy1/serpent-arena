#include "common/args.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>

sa_status sa_parse_ulong(const char *text, unsigned long min, unsigned long max,
                         unsigned long *out)
{
    if (text == NULL || out == NULL || min > max) {
        return SA_ERR_INVALID_ARG;
    }
    /* strtoul accepts leading whitespace and a '-' sign (wrapping the value);
     * we want neither, so require the first character to be a digit. */
    if (!isdigit((unsigned char)text[0])) {
        return SA_ERR_INVALID_ARG;
    }

    errno = 0;
    char *end = NULL;
    const unsigned long value = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0') {
        return SA_ERR_INVALID_ARG;
    }
    if (value < min || value > max) {
        return SA_ERR_INVALID_ARG;
    }
    *out = value;
    return SA_OK;
}

sa_status sa_parse_port(const char *text, uint16_t *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    unsigned long value = 0;
    const sa_status status = sa_parse_ulong(text, 1, UINT16_MAX, &value);
    if (status == SA_OK) {
        *out = (uint16_t)value;
    }
    return status;
}
