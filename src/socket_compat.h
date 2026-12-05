// OutRun - Winsock names on POSIX sockets, for the LAN discovery, session
// search and ping code (lan_discovery.cpp, local_session_search.cpp,
// multiplayer_ping.cpp, multiplayer_options.cpp). On Windows: winsock2.h.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
// select()'s first argument: ignored by Winsock.
inline int OutrunSelectWidth(int) { return 0; }

#else

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

using SOCKET = int;
using u_long = unsigned long;
#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
#define SOCKET_ERROR (-1)
#endif
inline int closesocket(SOCKET s) { return ::close(s); }
inline int ioctlsocket(SOCKET s, unsigned long request, u_long* value) {
  int v = static_cast<int>(*value);
  return ::ioctl(s, request, &v);
}
// No Winsock start-up outside Windows.
struct WSADATA {};
#define MAKEWORD(a, b) static_cast<uint16_t>(((b) << 8) | (a))
inline int WSAStartup(uint16_t, WSADATA*) { return 0; }
inline int WSACleanup() { return 0; }
// select()'s first argument: one past the highest descriptor in the sets.
inline int OutrunSelectWidth(int highest) { return highest + 1; }

#endif
