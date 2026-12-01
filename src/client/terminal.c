#include "client/terminal.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ANSI_ENTER "\x1b[?25l\x1b[2J\x1b[H" /* hide cursor, clear, home */
#define ANSI_LEAVE "\x1b[0m\x1b[?25h\r\n"   /* reset colours, show cursor */

static void write_string(const char *text)
{
    const size_t length = strlen(text);
    /* Best effort: a failed cosmetic write must not abort the program. */
    if (write(STDOUT_FILENO, text, length) < 0) {
        return;
    }
}

sa_status sa_terminal_enter(sa_terminal *term, int fd)
{
    if (term == NULL || fd < 0) {
        return SA_ERR_INVALID_ARG;
    }
    memset(term, 0, sizeof *term);
    term->fd = fd;
    if (!isatty(fd) || tcgetattr(fd, &term->original) != 0) {
        return SA_ERR_IO;
    }

    struct termios raw = term->original;
    raw.c_lflag &= (tcflag_t) ~(ICANON | ECHO); /* keep ISIG for Ctrl-C */
    raw.c_iflag &= (tcflag_t) ~(IXON | ICRNL);
    raw.c_cc[VMIN] = 0;  /* read() returns immediately ... */
    raw.c_cc[VTIME] = 0; /* ... even when no key is pending */
    if (tcsetattr(fd, TCSAFLUSH, &raw) != 0) {
        return SA_ERR_IO;
    }
    term->active = true;
    write_string(ANSI_ENTER);
    return SA_OK;
}

void sa_terminal_restore(sa_terminal *term)
{
    if (term == NULL || !term->active) {
        return;
    }
    (void)tcsetattr(term->fd, TCSAFLUSH, &term->original);
    term->active = false;
    write_string(ANSI_LEAVE);
}
