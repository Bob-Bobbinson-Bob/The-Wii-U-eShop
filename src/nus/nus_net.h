#pragma once
/**
 * Streaming HTTP/1.0 GET for the NUS CDN.
 *
 * NUSspli uses libcurl for this (src/downloader.c, downloadFile()); inside the eShop applet
 * curl is not an option, so this is the transport half of downloadFile() rewritten on the
 * console's own socket library, the same way The Wii U eShop already talks to its store (see
 * local_server.cpp, dl_main()). Everything the user sees - resume, progress, cancellation,
 * HTTP status handling - keeps NUSspli's behaviour.
 *
 * The NUS CDN speaks plain HTTP (NUSspli DOWNLOAD_URL), so no TLS is involved.
 */
#include <cstdint>

// Receives the body. Returns false to abort (disk full, ...).
typedef bool (*NusSink)(void *ctx, const uint8_t *data, uint32_t len);

// True while the transfer may continue (job not cancelled, eShop not closing).
typedef bool (*NusKeepGoing)(void *ctx);

enum NusNetResult {
    NUS_NET_OK = 0,
    NUS_NET_DNS = -1,
    NUS_NET_SOCKET = -2,
    NUS_NET_CONNECT = -3,
    NUS_NET_SEND = -4,
    NUS_NET_PROTOCOL = -5,
    NUS_NET_HTTP404 = -6,   // the file is not on the CDN
    NUS_NET_HTTP = -7,      // any other non-200/206 answer
    NUS_NET_WRITE = -8,
    NUS_NET_CANCELLED = -9,
    NUS_NET_TIMEOUT = -10,
};

/**
 * GET http://host:port/path with an optional resume offset.
 * @param resume      bytes already on disk; sent as "Range: bytes=<resume>-" like curl's
 *                    CURLOPT_RESUME_FROM_LARGE in NUSspli's downloadFile().
 * @param got         body bytes received by this call (not including @p resume).
 * @param total       expected body length (0 when the server does not say).
 * @param status      HTTP status code of the answer.
 * @return NUS_NET_OK or an error. NUS_NET_HTTP404 tells the caller to fall back to a fake
 *         ticket (NUSspli: "Fake ticket needed", downloadFile() returns 2).
 */
int nus_net_get(const char *host, int port, const char *path, uint64_t resume, NusSink sink, void *ctx,
                NusKeepGoing keep, uint64_t *got, uint64_t *total, int *status);

/**
 * The eShop is closing: close any socket a transfer is blocked on, so socket_lib_finish() cannot
 * pull the socket library out from under a recv(). Safe to call from another thread.
 */
void nus_net_closing();

/**
 * DNS lookup and TCP connect check of @p host:@p port from this process. Sends no data. Used by
 * the Download Management handoff diagnostics when RegisterTitlePackageTask fails with
 * 105-0229 (EC_CONNECT: NIM's shop client cannot connect).
 * @param timeout_s  seconds to wait for the connect.
 * @return NUS_NET_OK (connected), NUS_NET_DNS (no DNS answer) or NUS_NET_SOCKET /
 *         NUS_NET_CONNECT (refused or timed out).
 */
int nus_net_tcp_probe(const char *host, int port, int timeout_s);
