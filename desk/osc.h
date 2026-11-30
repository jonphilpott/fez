/* OSC input over UDP (osc.c): a socket bound to 127.0.0.1, so only programs on this machine can reach it. Only main.c uses
   it. What the packets mean is the desk's business (desk_osc_packet in setup.c), as with MIDI. */
#ifndef FEZ_OSC_H
#define FEZ_OSC_H

int  osc_open(int port);           /* listen on 127.0.0.1:port; 0 ok, -1 failed (port taken, or no sockets here) */
void osc_close(void);
int  osc_read(unsigned char *buf, int max);   /* one waiting packet into buf; returns its length, 0 if none waits */

#endif
