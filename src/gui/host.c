/* getifaddrs() is a BSD/glibc extension outside strict POSIX. */
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif

#include "gui/host.h"

#include "client/client.h"
#include "server/server.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

typedef struct host_bot {
    pthread_t thread;
    sa_client_config config;
} host_bot;

struct sa_host {
    sa_server *server;
    pthread_t server_thread;
    sa_status server_status;
    host_bot bots[SA_HOST_MAX_BOTS];
    size_t bot_count;
};

static void *server_main(void *arg)
{
    sa_host *host = arg;
    host->server_status = sa_server_run(host->server);
    return NULL;
}

static void *bot_main(void *arg)
{
    host_bot *bot = arg;
    sa_client_result result;
    SA_IGNORE(sa_client_run(&bot->config, &result)); /* bots are best effort */
    return NULL;
}

sa_status sa_host_start(uint16_t port, sa_host **out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    *out = NULL;
    sa_host *host = calloc(1, sizeof *host);
    if (host == NULL) {
        return SA_ERR_RESOURCE;
    }

    sa_server_config config;
    sa_server_default_config(&config);
    config.port = port; /* bind_host stays empty: all interfaces, so the LAN can join */
    sa_status status = sa_server_create(&config, &host->server);
    if (status != SA_OK) {
        free(host);
        return status;
    }
    if (pthread_create(&host->server_thread, NULL, server_main, host) != 0) {
        sa_server_destroy(host->server);
        free(host);
        return SA_ERR_RESOURCE;
    }
    *out = host;
    return SA_OK;
}

uint16_t sa_host_port(const sa_host *host)
{
    return host == NULL ? 0 : sa_server_port(host->server);
}

sa_status sa_host_add_bot(sa_host *host)
{
    if (host == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    if (host->bot_count >= SA_HOST_MAX_BOTS) {
        return SA_ERR_FULL;
    }
    host_bot *bot = &host->bots[host->bot_count];
    memset(&bot->config, 0, sizeof bot->config);
    bot->config.host = "127.0.0.1";
    bot->config.port = sa_server_port(host->server);
    snprintf(bot->config.name, sizeof bot->config.name, "bot-%zu", host->bot_count + 1);
    bot->config.bot = true;
    bot->config.render = false;
    /* No stop flag: a bot is an ordinary network client and leaves when the
     * server hangs up on it (sa_host_stop). Sharing a flag between threads
     * would need atomics; the socket already is the synchronisation. */
    bot->config.stop_flag = NULL;
    if (pthread_create(&bot->thread, NULL, bot_main, bot) != 0) {
        return SA_ERR_RESOURCE;
    }
    ++host->bot_count;
    return SA_OK;
}

size_t sa_host_bot_count(const sa_host *host)
{
    return host == NULL ? 0 : host->bot_count;
}

void sa_host_stop(sa_host *host)
{
    if (host == NULL) {
        return;
    }
    /* Stopping the server shuts down every client socket, so the bot
     * threads notice the closed connection and return on their own. */
    sa_server_stop(host->server);
    pthread_join(host->server_thread, NULL);
    for (size_t i = 0; i < host->bot_count; ++i) {
        pthread_join(host->bots[i].thread, NULL);
    }
    sa_server_destroy(host->server);
    free(host);
}

/* Lower rank = shown first. Private LAN ranges are what friends need. */
static int address_rank(uint32_t ip)
{
    const uint32_t a = ip >> 24;
    const uint32_t b = (ip >> 16) & 0xFFu;
    if (a == 192 && b == 168) {
        return 0;
    }
    if (a == 10 || (a == 172 && b >= 16 && b <= 31)) {
        return 1;
    }
    return 2;
}

size_t sa_lan_addresses(char out[][SA_ADDR_BUF], size_t max)
{
    if (out == NULL || max == 0) {
        return 0;
    }
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) {
        return 0;
    }

    size_t count = 0;
    for (int rank = 0; rank <= 2 && count < max; ++rank) {
        for (const struct ifaddrs *it = list; it != NULL && count < max; it = it->ifa_next) {
            if (it->ifa_addr == NULL || it->ifa_addr->sa_family != AF_INET ||
                (it->ifa_flags & IFF_UP) == 0 || (it->ifa_flags & IFF_LOOPBACK) != 0) {
                continue;
            }
            struct sockaddr_in addr;
            memcpy(&addr, it->ifa_addr, sizeof addr);
            const uint32_t ip = ntohl(addr.sin_addr.s_addr);
            const bool link_local = (ip >> 16) == 0xA9FEu; /* 169.254.x.x */
            if (link_local || address_rank(ip) != rank) {
                continue;
            }
            if (inet_ntop(AF_INET, &addr.sin_addr, out[count], SA_ADDR_BUF) == NULL) {
                continue;
            }
            bool duplicate = false;
            for (size_t i = 0; i < count; ++i) {
                duplicate = duplicate || strcmp(out[i], out[count]) == 0;
            }
            if (!duplicate) {
                ++count;
            }
        }
    }
    freeifaddrs(list);
    return count;
}
