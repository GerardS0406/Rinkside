#pragma once

#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <rex/platform/socket.h>

using SOCKET = int;
using SocketLength = socklen_t;
constexpr int INVALID_SOCKET = -1;
inline void closesocket(int fd) { close(fd); }

// XAM's socket errors use the Winsock numbering on every host. Preserve a
// translated send failure across logging, until the caller can return it.
inline thread_local int saved_socket_error = 0;
inline void WSASetLastError(int error) {
  saved_socket_error = error;
  errno = 0;
}
inline int WSAGetLastError() {
  int error = saved_socket_error;
  saved_socket_error = 0;
  return error ? error : (errno ? int(rex::platform::GetSocketError()) : 0);
}
