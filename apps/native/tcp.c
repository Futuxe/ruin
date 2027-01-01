// Fixed slots, single event-loop owner, numeric addresses only. The caller
// retains all application data and chooses how long to wait for readiness.
#include <limits.h>
#include <string.h>
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Handle;
typedef int SockLen;
#define close_socket closesocket
#define INVALID_FD INVALID_SOCKET
static bool again(void) {
    int code = WSAGetLastError();
    return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS || code == WSAEINTR;
}
static bool configure(Handle h) {
    u_long flag = 1;
    return !ioctlsocket(h, FIONBIO, &flag);
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Handle;
typedef socklen_t SockLen;
#define close_socket close
#define INVALID_FD (-1)
static bool again(void) {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
}
static bool configure(Handle h) {
    if (h >= FD_SETSIZE) return false;
    int flags = fcntl(h, F_GETFL);
    if (flags < 0 || fcntl(h, F_SETFL, flags | O_NONBLOCK) < 0 ||
        fcntl(h, F_SETFD, FD_CLOEXEC) < 0) return false;
#ifdef SO_NOSIGPIPE
    int yes = 1;
    if (setsockopt(h, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes)) return false;
#endif
    return true;
}
#endif

enum { LIMIT = 16 };
static struct Channel { Handle fd; bool active, pending; } sockets[LIMIT];
static bool initialized;

bool rj_native_tcp_open(void) {
    if (initialized) return false;
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data)) return false;
#endif
    initialized = true;
    return true;
}

void rj_native_tcp_close(uint64_t slot) {
    if (slot < LIMIT && sockets[slot].active) {
        close_socket(sockets[slot].fd);
        sockets[slot].active = false;
    }
}

void rj_native_tcp_shutdown(void) {
    if (!initialized) return;
    for (unsigned i = 0; i < LIMIT; ++i) rj_native_tcp_close(i);
#ifdef _WIN32
    WSACleanup();
#endif
    initialized = false;
}

bool rj_native_tcp_start(uint64_t slot, const char *address, uint64_t port) {
    if (!initialized || slot >= LIMIT || sockets[slot].active || !port || port > 65535) return false;
    union { struct sockaddr_in v4; struct sockaddr_in6 v6; } addr = {0};
    SockLen len;
    int family;
    if (inet_pton(AF_INET, address, &addr.v4.sin_addr) == 1) {
        family = addr.v4.sin_family = AF_INET;
        addr.v4.sin_port = htons((uint16_t)port);
        len = sizeof addr.v4;
    } else if (inet_pton(AF_INET6, address, &addr.v6.sin6_addr) == 1) {
        family = addr.v6.sin6_family = AF_INET6;
        addr.v6.sin6_port = htons((uint16_t)port);
        len = sizeof addr.v6;
    } else return false;
    Handle fd = socket(family, SOCK_STREAM, IPPROTO_TCP);
    if (fd == INVALID_FD) return false;
    if (!configure(fd)) { close_socket(fd); return false; }
    bool pending = connect(fd, (struct sockaddr *)&addr, len) != 0;
    if (pending && !again()) { close_socket(fd); return false; }
    sockets[slot] = (struct Channel){fd, true, pending};
    return true;
}

// 1 ready, 0 no progress, -1 error. Always close after an error.
int64_t rj_native_tcp_wait(uint64_t slot, bool write_ready, uint64_t timeout_ms) {
    if (slot >= LIMIT || !sockets[slot].active || timeout_ms > 60000) return -1;
    struct Channel *s = &sockets[slot];
    fd_set read_set, write_set, errors;
    FD_ZERO(&read_set); FD_ZERO(&write_set); FD_ZERO(&errors);
    if (!write_ready) FD_SET(s->fd, &read_set);
    if (write_ready || s->pending) FD_SET(s->fd, &write_set);
    FD_SET(s->fd, &errors);
    struct timeval tv = {(long)(timeout_ms/1000), (long)(timeout_ms%1000)*1000};
#ifdef _WIN32
    int nfds = 0;
#else
    int nfds = s->fd + 1;
#endif
    int rc = select(nfds, &read_set, &write_set, &errors, &tv);
    if (rc < 0) return again() ? 0 : -1;
    if (!rc) return 0;
    if (s->pending || FD_ISSET(s->fd, &errors)) {
        int error = 0;
        SockLen len = sizeof error;
        if (getsockopt(s->fd, SOL_SOCKET, SO_ERROR, (char *)&error, &len) ||
            error || FD_ISSET(s->fd, &errors)) return -1;
        s->pending = false;
    }
    return write_ready ? !!FD_ISSET(s->fd, &write_set) : !!FD_ISSET(s->fd, &read_set);
}

int64_t rj_native_tcp_write(uint64_t slot, uint8_t *src, uint64_t cap, uint64_t offset, uint64_t n) {
    if (slot >= LIMIT || !sockets[slot].active || offset > cap || n > cap-offset || n > INT_MAX) return -1;
    if (!n || sockets[slot].pending) return 0;
    int flags = 0;
#ifdef MSG_NOSIGNAL
    flags = MSG_NOSIGNAL;
#endif
    int sent = (int)send(sockets[slot].fd, (const char *)src+offset, (int)n, flags);
    return sent < 0 && again() ? 0 : sent;
}

int64_t rj_native_tcp_read(uint64_t slot, uint8_t *dst, uint64_t cap) {
    if (slot >= LIMIT || !sockets[slot].active || !cap || cap > INT_MAX) return -1;
    if (sockets[slot].pending) return 0;
    int got = (int)recv(sockets[slot].fd, (char *)dst, (int)cap, 0);
    if (!got) return -2;
    return got < 0 && again() ? 0 : got;
}
