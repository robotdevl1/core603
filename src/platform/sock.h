#pragma once
// Sockets on Linux (POSIX) and Windows (Winsock), behind a few names, for
// the link (src/net/link.cpp). A socket is held as an int on both: Winsock's
// SOCKET values fit, and INVALID_SOCKET becomes -1.
#include <cstddef>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace plat {

#ifdef _WIN32
inline bool sock_start() {
    static const bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    return ok;
}
inline int sock_open(int af, int type) { if (!sock_start()) return -1; SOCKET s = ::socket(af, type, 0); return s == INVALID_SOCKET ? -1 : int(s); }
inline void sock_close(int fd) { ::closesocket(SOCKET(fd)); }
inline int sock_error() { return WSAGetLastError(); }
inline bool sock_interrupted(int e) { return e == WSAEINTR; }
inline bool sock_in_progress(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
inline int sock_timed_out() { return WSAETIMEDOUT; }
inline std::string sock_error_text(int e) {
    char buf[256] = {};
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, DWORD(e), 0, buf, sizeof buf, nullptr);
    std::string s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == '.')) s.pop_back();
    return s;
}
inline void sock_nonblocking(int fd, bool on) { u_long v = on; ioctlsocket(SOCKET(fd), FIONBIO, &v); }
// poll one socket: > 0 ready, 0 timed out, < 0 error; revents if asked
inline int sock_poll(int fd, short events, int wait_ms, short* revents = nullptr) {
    WSAPOLLFD pf{}; pf.fd = SOCKET(fd); pf.events = events;
    int r = WSAPoll(&pf, 1, wait_ms);
    if (revents) *revents = pf.revents;
    return r;
}
inline long sock_send(int fd, const void* p, size_t n) { return ::send(SOCKET(fd), (const char*)p, int(n), 0); }
inline long sock_recv(int fd, void* p, size_t n, int flags = 0) { return ::recv(SOCKET(fd), (char*)p, int(n), flags); }
inline long sock_sendto(int fd, const void* p, size_t n, const sockaddr* a, int al) { return ::sendto(SOCKET(fd), (const char*)p, int(n), 0, a, al); }
inline long sock_recvfrom(int fd, void* p, size_t n, sockaddr* a, int* al) { return ::recvfrom(SOCKET(fd), (char*)p, int(n), 0, a, al); }
inline int sock_set_int(int fd, int level, int name, int v) { return setsockopt(SOCKET(fd), level, name, (const char*)&v, sizeof v); }
inline int sock_get_error(int fd) { int e = 0; int l = sizeof e; getsockopt(SOCKET(fd), SOL_SOCKET, SO_ERROR, (char*)&e, &l); return e; }
inline int sock_accept(int fd) { SOCKET s = ::accept(SOCKET(fd), nullptr, nullptr); return s == INVALID_SOCKET ? -1 : int(s); }
inline int sock_bind(int fd, const sockaddr* a, int al) { return ::bind(SOCKET(fd), a, al); }
inline int sock_listen(int fd, int n) { return ::listen(SOCKET(fd), n); }
inline int sock_connect(int fd, const sockaddr* a, int al) { return ::connect(SOCKET(fd), a, al); }
// Windows' SO_REUSEADDR lets a second program take a TCP port in use: only for UDP there
constexpr bool reuse_tcp_port = false;
using sock_len = int;
#else
inline bool sock_start() { return true; }
inline int sock_open(int af, int type) { return ::socket(af, type, 0); }
inline void sock_close(int fd) { ::close(fd); }
inline int sock_error() { return errno; }
inline bool sock_interrupted(int e) { return e == EINTR; }
inline bool sock_in_progress(int e) { return e == EINPROGRESS; }
inline int sock_timed_out() { return ETIMEDOUT; }
inline std::string sock_error_text(int e) { return strerror(e); }
inline void sock_nonblocking(int fd, bool on) {
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, on ? fl | O_NONBLOCK : fl & ~O_NONBLOCK);
}
inline int sock_poll(int fd, short events, int wait_ms, short* revents = nullptr) {
    pollfd pf{fd, events, 0};
    int r = ::poll(&pf, 1, wait_ms);
    if (revents) *revents = pf.revents;
    return r;
}
inline long sock_send(int fd, const void* p, size_t n) { return ::send(fd, p, n, MSG_NOSIGNAL); }
inline long sock_recv(int fd, void* p, size_t n, int flags = 0) { return ::recv(fd, p, n, flags); }
inline long sock_sendto(int fd, const void* p, size_t n, const sockaddr* a, socklen_t al) { return ::sendto(fd, p, n, 0, a, al); }
inline long sock_recvfrom(int fd, void* p, size_t n, sockaddr* a, socklen_t* al) { return ::recvfrom(fd, p, n, 0, a, al); }
inline int sock_set_int(int fd, int level, int name, int v) { return setsockopt(fd, level, name, &v, sizeof v); }
inline int sock_get_error(int fd) { int e = 0; socklen_t l = sizeof e; getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l); return e; }
inline int sock_accept(int fd) { return ::accept(fd, nullptr, nullptr); }
inline int sock_bind(int fd, const sockaddr* a, socklen_t al) { return ::bind(fd, a, al); }
inline int sock_listen(int fd, int n) { return ::listen(fd, n); }
inline int sock_connect(int fd, const sockaddr* a, socklen_t al) { return ::connect(fd, a, al); }
constexpr bool reuse_tcp_port = true;
using sock_len = socklen_t;
#endif

} // namespace plat
