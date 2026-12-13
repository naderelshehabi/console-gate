#ifndef TEST_WINSOCKX_H
#define TEST_WINSOCKX_H

#include <sys/select.h>

typedef int SOCKET;
typedef unsigned short u_short;
typedef unsigned long u_long;
struct sockaddr { unsigned short sa_family; char data[14]; };
struct in_addr { unsigned long s_addr; };
struct sockaddr_in {
  unsigned short sin_family;
  unsigned short sin_port;
  struct in_addr sin_addr;
};

#define INVALID_SOCKET (-1)
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define SOL_SOCKET 0xffff
#define SO_BROADCAST 0x20
#define SO_RCVTIMEO 0x1006
#define SO_SNDTIMEO 0x1005
#define SO_ERROR 0x1007
#define FIONBIO 0x8004667eUL
#define WSAEWOULDBLOCK 10035
#define WSAEINPROGRESS 10036
#define INADDR_BROADCAST 0xffffffffUL

SOCKET socket(int family, int type, int protocol);
int setsockopt(SOCKET socket, int level, int option, const char *value, int length);
int getsockopt(SOCKET socket, int level, int option, char *value, int *length);
int ioctlsocket(SOCKET socket, unsigned long command, u_long *value);
int WSAGetLastError(void);
int connect(SOCKET socket, const struct sockaddr *address, int length);
int closesocket(SOCKET socket);
int send(SOCKET socket, const char *buffer, int length, int flags);
int recv(SOCKET socket, char *buffer, int length, int flags);
int sendto(SOCKET socket, const char *buffer, int length, int flags,
           const struct sockaddr *address, int address_length);
int recvfrom(SOCKET socket, char *buffer, int length, int flags,
             struct sockaddr *address, int *address_length);
unsigned short htons(unsigned short value);
unsigned long inet_addr(const char *text);
char *inet_ntoa(struct in_addr address);

#endif
