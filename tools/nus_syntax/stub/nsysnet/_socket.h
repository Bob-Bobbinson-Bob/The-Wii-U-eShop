#pragma once
#include <cstdint>
#include <cstddef>

#define AF_INET 2
#define SOCK_STREAM 1
#define IPPROTO_TCP 6
#define SOL_SOCKET 0xffff
#define SO_NBIO 0x2000
#define SO_BIO 0x2001
#define SO_ERROR 0x1007
#define SO_REUSEADDR 0x0004

struct in_addr {
    uint32_t s_addr;
};
struct sockaddr {
    uint8_t sa_len;
    uint8_t sa_family;
    char sa_data[14];
};
struct sockaddr_in {
    uint8_t sin_len;
    uint8_t sin_family;
    uint16_t sin_port;
    struct in_addr sin_addr;
    uint8_t sin_zero[8];
};
typedef uint32_t socklen_t;

#define NSYSNET_FD_SETSIZE 1024
struct nsysnet_fd_set {
    uint32_t bits[NSYSNET_FD_SETSIZE / 32];
};
#define NSYSNET_FD_ZERO(set) (void) (set)
#define NSYSNET_FD_SET(fd, set) (void) (fd), (void) (set)
struct nsysnet_timeval {
    int32_t tv_sec;
    int32_t tv_usec;
};

int socket(int domain, int type, int protocol);
int socketclose(int s);
int connect(int s, const struct sockaddr *addr, socklen_t len);
int send(int s, const void *buf, int len, int flags);
int recv(int s, void *buf, int len, int flags);
int shutdown(int s, int how);
int select(int nfds, nsysnet_fd_set *r, nsysnet_fd_set *w, nsysnet_fd_set *e, struct nsysnet_timeval *tv);
int setsockopt(int s, int level, int opt, const void *val, socklen_t len);
int getsockopt(int s, int level, int opt, void *val, socklen_t *len);
int socketlasterr(void);

uint16_t htons(uint16_t v);
uint32_t htonl(uint32_t v);
uint16_t ntohs(uint16_t v);
uint32_t ntohl(uint32_t v);
