#pragma once
/**
 * Minimal HTTPS GET client: mbedtls over the system sockets (nsysnet), so it works in any process
 * without wut's socket layer. Waits are cut in 250 ms slices and stop as soon as keep_going()
 * returns false. The server certificate is not checked: callers only fetch public data and check
 * it themselves (SHA-256 pins) or only show it (reviews).
 */
#include <cstdint>

typedef bool (*KeepGoing)();

// GET https://host/path (path starts with '/'). When the server answers, returns the body length
// (body moved to the start of buf) and detail = the HTTP status code, whatever it is.
// Otherwise a negative step: -1 connect, -2 TLS, -3 request, -4 read, -5 not HTTP,
// -6 response larger than cap, -7 out of memory; detail = the mbedtls error code if any.
int https_get(const char *host, const char *path, uint8_t *buf, int cap, int *detail, KeepGoing keepGoing);

// Same, over plain HTTP (port 80): no cryptography at all. Used inside the eShop, where the TLS
// handshake's maths (ECDSA/ECDHE on this CPU) froze the browser.
int http_get(const char *host, const char *path, uint8_t *buf, int cap, int *detail, KeepGoing keepGoing);
// POST head+body (application/octet-stream) over plain HTTP; the answer like http_get.
int http_post(const char *host, const char *path, const uint8_t *head, int headLen, const uint8_t *body, int bodyLen,
              uint8_t *buf, int cap, int *detail, KeepGoing keepGoing);

// Streaming HTTPS GET of a large file into destPath (append when resumeFrom > 0 with Range).
// Follows up to 5 HTTPS redirects (GitHub release downloads redirect twice). *httpStatus is the
// last HTTP status, *detail the last mbedtls error (if any). Returns one of the HTTPS_FILE_* codes.
// onProgress (optional) receives the total bytes now in destPath, including the resume offset.
typedef void (*DownloadProgress)(uint32_t gotBytes, void *ctx);
enum {
    HTTPS_FILE_OK = 0,
    HTTPS_FILE_PAUSED = -1,
    HTTPS_FILE_CONNECT = -2,
    HTTPS_FILE_TLS = -3,
    HTTPS_FILE_REQUEST = -4,
    HTTPS_FILE_PROTOCOL = -5,
    HTTPS_FILE_REDIRECT = -6,
    HTTPS_FILE_HTTP = -7,
    HTTPS_FILE_IO = -8,
    HTTPS_FILE_TOO_BIG = -9,
    HTTPS_FILE_MEMORY = -10,
};
int https_download_file(const char *host, const char *path, const char *destPath, uint32_t resumeFrom,
                        uint32_t maxSize, KeepGoing keepGoing, DownloadProgress onProgress, void *progressCtx,
                        int *httpStatus, int *detail);

// Sink for https_download_file_sink (used inside the eShop process, where the wut "fs:/"
// devoptab does not work and files are written through an FSA session instead).
// open(resumeFrom, append): append is true for HTTP 206 and means bytes [0, resumeFrom) are
// already in the destination and writing continues at resumeFrom; false starts at offset 0 and
// discards old bytes. write() receives the body in order. finish() flushes and closes once.
struct HttpsFileSink {
    void *ctx;
    bool (*open)(void *ctx, uint32_t resumeFrom, bool append);
    bool (*write)(void *ctx, const uint8_t *data, uint32_t len);
    bool (*finish)(void *ctx);
};
int https_download_file_sink(const char *host, const char *path, uint32_t resumeFrom, uint32_t maxSize,
                             KeepGoing keepGoing, DownloadProgress onProgress, void *progressCtx,
                             const HttpsFileSink *sink, int *httpStatus, int *detail);
