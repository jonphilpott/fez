/* Shared by the SDL main loop, audio callback and device setup. */
#ifndef FEZ_HOST_H
#define FEZ_HOST_H

#include "desk.h"

/* in host_devices.c */
void host_setup_init(void);
void setup_apply(Desk *d, int what);
void host_inputs_start(int handheld);
void host_inputs_poll(void);
void host_inputs_close(void);

/* in main.c */
extern FezSynth display_synth;            /* also used by the speed test between frames */
extern FezSynth synth;                    /* the one synth; changed only under audio_lock */
extern Desk desk;
extern char home_fez[400];                /* "~/FEZ/": where recordings and patches live ("" if there is no home folder) */

/* in host_audio.c: read by the main loop for the status bar and the scope (written by the audio thread; see audio_cb) */
extern float scope_ring[2 * SCOPE_RING];  /* the last SCOPE_RING output frames, interleaved left and right */
extern unsigned scope_head;      /* total frames written; the newest is at (scope_head - 1) % SCOPE_RING */
extern float out_peak;           /* recent output level, for the scope's header */
extern float cpu_avg, cpu_peak;  /* the load meter: the callback's time over its buffer's length, smoothed and worst */
extern int clip_left;            /* samples left to show the CLIP flag */
extern double buffer_secs;                /* how long one audio buffer lasts */
#define CPU_PEAK_HOLD 3.0                 /* seconds the worst reading is kept (the lock's worst too, in main.c) */

int  open_audio(const char *name);        /* open (or reopen) the output by name, "" the default: 0 ok, 1 on the default instead, -1 none */
void close_audio(void);                  /* at quit */
void audio_lock(void);                    /* hold the audio thread off while the synth is changed ... */
void audio_unlock(void);                  /* ... and let it go */
void rec_tick(void);                      /* once a loop: start or stop a take as asked (desk.rec_toggle), write what is queued */
void rec_stop(void);                      /* finish the take (also at quit, so the file's header is right) */
void run_bench(void);                     /* the speed test: sets desk.bench_score */

#endif
