/* Writing the recording to disk as a WAV file: 24-bit PCM, two channels. Only this module touches the recording file.
   The audio thread never calls this (disk writes can stall for many milliseconds). host_audio.c passes it samples from a ring buffer. */
#ifndef FEZ_WAVREC_H
#define FEZ_WAVREC_H
#include <stdio.h>

typedef struct { FILE *f; unsigned long frames; int rate, failed; } WavRec;

int  wavrec_start(WavRec *w, const char *path, int rate);          /* 0 ok, 1 name taken, -1 could not create the file */
int  wavrec_write(WavRec *w, const float *lr, int frames);         /* `frames` left/right pairs, interleaved (2 * frames floats); 0 ok, -1 write failed (disk full),
                                                                      1 the file is full (WAVREC_MAX_FRAMES): what fits is written, the rest dropped */
/* A WAV file holds its sizes in 32 bits, so the sound in one file stops at 4 GB, 4 hours and 8 minutes at 48 kHz (the header's
   36 bytes count too). 24-bit stereo is 6 bytes a frame. */
#define WAVREC_MAX_FRAMES ((0xFFFFFFFFul - 36) / 6)
int  wavrec_stop(WavRec *w);                                       /* fix the header sizes and close; 0 ok, -1 failed */

#endif
