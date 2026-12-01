#include "common/status.h"

const char *sa_status_str(sa_status status)
{
    switch (status) {
    case SA_OK:
        return "ok";
    case SA_ERR_INVALID_ARG:
        return "invalid argument";
    case SA_ERR_FULL:
        return "capacity exhausted";
    case SA_ERR_NOT_FOUND:
        return "not found";
    case SA_ERR_PROTOCOL:
        return "protocol violation";
    case SA_ERR_VERSION:
        return "protocol version mismatch";
    case SA_ERR_TOO_LARGE:
        return "data too large";
    case SA_ERR_IO:
        return "I/O error";
    case SA_ERR_CLOSED:
        return "connection closed";
    case SA_ERR_TIMEOUT:
        return "timed out";
    case SA_ERR_REJECTED:
        return "rejected by server";
    case SA_ERR_RESOLVE:
        return "host name not found";
    case SA_ERR_REFUSED:
        return "connection refused";
    case SA_ERR_INTERRUPTED:
        return "interrupted";
    case SA_ERR_RESOURCE:
        return "out of resources";
    }
    return "unknown status";
}
