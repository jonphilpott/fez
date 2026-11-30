/* OSC input over UDP (see osc.h). Nothing here knows what an OSC message is: it only opens the socket and hands over
   whole packets. UDP keeps packet edges (one send arrives as one read), so no ring or framing is needed.

   The socket is "non-blocking": a read with nothing waiting returns at once instead of waiting, so the main loop can ask
   every frame without stalling. It is bound to 127.0.0.1 (the "loopback" address), which the system only routes from this
   same machine: nothing on the network can move the pots. */
#include "osc.h"

#if defined(_WIN32)
/* ponytail: no OSC on Windows yet (winsock needs WSAStartup and -lws2_32); add it when someone asks */
int  osc_open(int port) { (void)port; return -1; }
void osc_close(void) {}
int  osc_read(unsigned char *buf, int max) { (void)buf; (void)max; return 0; }

#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int sock = -1;

int osc_open(int port) {
  osc_close();
  /* 1) a UDP socket ("datagram": whole packets, no connection) */
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) return -1;
  /* 2) bound to 127.0.0.1:port (htons/htonl put the numbers in network byte order, big-endian) */
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons((unsigned short)port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  /* 3) non-blocking, so osc_read never waits */
  if (bind(sock, (struct sockaddr *)&a, sizeof a) < 0 || fcntl(sock, F_SETFL, O_NONBLOCK) < 0) { osc_close(); return -1; }
  return 0;
}

void osc_close(void) { if (sock >= 0) close(sock); sock = -1; }

int osc_read(unsigned char *buf, int max) {
  if (sock < 0) return 0;
  long n = recv(sock, buf, (size_t)max, 0);   /* -1 with EAGAIN when nothing waits: treated as none */
  return n > 0 ? (int)n : 0;
}
#endif
