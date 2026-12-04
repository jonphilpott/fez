/* OSC over UDP (osc.c). Input: a socket bound to 127.0.0.1, so only programs on this machine can reach it. Output: packets
   sent to whatever IPv4 address the setup names. Only main.c uses it. What the packets mean is the desk's business
   (desk_osc_packet and desk_osc_encode in setup.c), as with MIDI. */
#ifndef FEZ_OSC_H
#define FEZ_OSC_H

int  osc_open(int port);           /* listen on 127.0.0.1:port; 0 ok, -1 failed (port taken, or no sockets here) */
void osc_close(void);
int  osc_read(unsigned char *buf, int max);   /* one waiting packet into buf; returns its length, 0 if none waits */

int  osc_out_open(const char *host, int port);   /* send to an IPv4 address; 0 ok, -1 not an address, or no sockets here */
void osc_out_close(void);
void osc_out_send(const unsigned char *buf, int len);   /* one packet; does nothing if not open */

#endif
