/* The SDL audio side of the app: the output device, the callback that renders the synth, the mute fade, the meters the
   status bar shows, recording to a WAV file, and the speed test. main.c (the window, the events and the main loop) and this
   file are the only ones that call SDL; host.h is what they share.

   Threads: SDL calls audio_cb on its own thread. Anything that CHANGES the synth from the main thread holds the audio lock
   (audio_lock), which pauses the callback for the moment it takes. */
#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "host.h"
#include "userpatch.h"
#include "wavrec.h"

static SDL_AudioDeviceID dev;
float scope_ring[2 * SCOPE_RING];  /* the last SCOPE_RING output frames, interleaved left and right, for the scope tab */
volatile unsigned scope_head;      /* total frames written; the newest is at (scope_head - 1) % SCOPE_RING */
volatile float out_peak;           /* recent output level, for the scope's header */
/* The load meter. The audio thread times itself: how long one callback takes, divided by how long the buffer it filled lasts.
   At 1.0 the synth only just meets its deadline; above that the audio crackles. Published to the main thread as plain
   volatile numbers (a torn read of a float only ever shows a slightly stale meter, so no lock is needed). */
volatile float cpu_avg, cpu_peak;
volatile int clip_left;            /* samples left to show the CLIP flag; reset to one second at every full-scale sample */
#define CPU_SMOOTH 0.05                   /* weight of each new reading in the average: about a fifth of a second */
/* Recording the output (stereo). The audio thread must never touch the disk, so it drops each finished sample into a ring buffer and the
   main thread (which runs every 16 ms or so) empties the ring into the WAV file. The ring holds about 1.4 s of stereo, far more than the
   main loop ever lags. head is written only by the audio thread, tail only by the main thread, so no lock is needed. */
#define REC_RING (1 << 17)
static float rec_ring[REC_RING];                            /* interleaved left, right: a frame is two entries, so head and tail always move by 2 */
static SDL_atomic_t rec_head, rec_tail, rec_drops;
static volatile int rec_on;
static WavRec wav;
static float mute_gain = 1.0f;            /* 1 sounding, 0 muted; glides between so muting never clicks */
#define MUTE_STEP (1.0f / 960.0f)         /* a full fade takes 960 samples: 20 ms at 48 kHz */

static void audio_cb(void *user, Uint8 *stream, int len) {
  (void)user;
  Uint64 t0 = SDL_GetPerformanceCounter();                   /* for the load meter: see the end of this function */
  float *out = (float *)stream;
  int frames = len / (int)(2 * sizeof(float));               /* interleaved stereo: left, right, left, right ... */
  fez_render_stereo(&synth, out, frames);
  /* Global mute (Shift+Esc). The synth keeps running underneath, so the delay tail and the loop carry on; only the output
     is faded. The gain moves one small step per sample towards its target, which is a 20 ms fade rather than a click.
     The same gain applies to both ears. */
  float mute_target = desk.muted ? 0.0f : 1.0f;
  float pk = out_peak * 0.9f;                                /* the meter falls away between buffers */
  unsigned head = scope_head;
  for (int i = 0; i < frames; i++) {
    if (mute_gain < mute_target) mute_gain = fminf(mute_gain + MUTE_STEP, mute_target);
    else if (mute_gain > mute_target) mute_gain = fmaxf(mute_gain - MUTE_STEP, mute_target);
    float l = out[2 * i] * mute_gain, r = out[2 * i + 1] * mute_gain;
    out[2 * i] = l; out[2 * i + 1] = r;
    unsigned slot = (head + (unsigned)i) & (SCOPE_RING - 1);
    scope_ring[2 * slot] = l; scope_ring[2 * slot + 1] = r;
    float loud = fmaxf(fabsf(l), fabsf(r));                  /* the meters follow the louder ear */
    if (loud > pk) pk = loud;
    if (loud >= 0.99f) clip_left = FEZ_SAMPLE_RATE;
  }
  scope_head = head + (unsigned)frames;
  if (rec_on) {                                              /* what goes to the speakers is what goes to the file (mute fade included) */
    /* The counters only grow, so after about 6 hours of one take they pass the top of an int. Signed overflow is undefined in
       C, but unsigned numbers wrap round by rule, and h - t stays right across the wrap, so the sums are done unsigned. */
    unsigned h = (unsigned)SDL_AtomicGet(&rec_head), t = (unsigned)SDL_AtomicGet(&rec_tail);
    for (int i = 0; i < frames; i++) {
      if (h - t >= REC_RING) { SDL_AtomicAdd(&rec_drops, 1); continue; }   /* the main thread fell behind: lose the frame, count it */
      rec_ring[h & (REC_RING - 1)] = out[2 * i]; rec_ring[(h + 1) & (REC_RING - 1)] = out[2 * i + 1];
      h += 2;
    }
    SDL_AtomicSet(&rec_head, (int)h);
  }
  out_peak = pk;
  if (clip_left > 0) clip_left -= frames;

  /* Load meter: time spent / time available. The peak is held for a few seconds, then restarts from the current reading. */
  static double peak_left = 0, peak = 0;
  double avail = (double)frames / FEZ_SAMPLE_RATE;
  double load = (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency() / avail;
  cpu_avg = (float)(cpu_avg + (load - cpu_avg) * CPU_SMOOTH);
  peak_left -= avail;
  if (load >= peak || peak_left <= 0) { peak = load; peak_left = CPU_PEAK_HOLD; }
  cpu_peak = (float)peak;
}

/* Move whatever the audio thread has queued into the file. Called often from the main loop; returns 0, -1 if the disk failed,
   or 1 if the file reached the WAV format's 4 GB limit. */
static int rec_drain(void) {
  int ok = 0;
  unsigned t = (unsigned)SDL_AtomicGet(&rec_tail), h = (unsigned)SDL_AtomicGet(&rec_head);   /* unsigned: see audio_cb */
  while (t != h) {
    unsigned n = h - t, start = t & (REC_RING - 1);
    if (n > REC_RING - start) n = REC_RING - start;          /* stop at the end of the ring; the next pass takes the wrapped part */
    int r = wavrec_write(&wav, rec_ring + start, (int)(n / 2));                    /* n counts floats; a frame is two */
    if (r < 0) ok = -1; else if (r > 0 && ok == 0) ok = 1;
    t += n;
  }
  SDL_AtomicSet(&rec_tail, (int)t);
  return ok;
}

/* Start a take: ~/FEZ/recordings/2026-11-25_041230_<patch name>.wav (the seconds keep two quick takes apart). */
static char rec_file[128];                                 /* the take's file name, without the folder, for the "saved" message */
static void rec_start(void) {
  char dir[560], path[700], name[64];
  if (!home_fez[0]) { desk_say(&desk, "NO RECORDINGS FOLDER"); return; }
  snprintf(dir, sizeof dir, "%srecordings/", home_fez);
  time_t now = time(NULL); struct tm *tm = localtime(&now);
  size_t k = 0;
  for (const char *c = desk.loaded_name; *c && k < sizeof name - 1; c++) if (userpatch_name_char_ok((unsigned char)*c)) name[k++] = *c;   /* only the characters a file name may hold */
  name[k] = '\0';
  char stamp[32]; strftime(stamp, sizeof stamp, "%Y-%m-%d_%H%M%S", tm);
  snprintf(path, sizeof path, "%s%s_%s.wav", dir, stamp, name);
  if (wavrec_start(&wav, path, FEZ_SAMPLE_RATE) != 0) { desk_say(&desk, "CANNOT CREATE THE RECORDING FILE"); return; }
  SDL_LockAudioDevice(dev);
  SDL_AtomicSet(&rec_head, 0); SDL_AtomicSet(&rec_tail, 0); SDL_AtomicSet(&rec_drops, 0);
  rec_on = 1;
  SDL_UnlockAudioDevice(dev);
  desk.recording = 1; desk.rec_secs = 0;
  snprintf(rec_file, sizeof rec_file, "%s_%s.wav", stamp, name);
  char m[256];
  snprintf(m, sizeof m, "RECORDING to %s (%s stops)", rec_file, desk_buttons(&desk) ? "Menu" : "Ctrl+T");
  desk_say(&desk, m); desk.msg_until = desk.now_ms + 3000;
}

void rec_stop(void) {
  SDL_LockAudioDevice(dev); rec_on = 0; SDL_UnlockAudioDevice(dev);     /* after this the audio thread no longer touches the ring */
  int bad = rec_drain(), full = wav.frames >= WAVREC_MAX_FRAMES;       /* full: the take reached the WAV format's 4 GB */
  if (bad > 0) bad = 0;                                                /* (1 means full, which is not a failure) */
  unsigned long frames = wav.frames; int drops = SDL_AtomicGet(&rec_drops);
  if (wavrec_stop(&wav) != 0) bad = -1;
  desk.recording = 0;
  int secs = (int)(frames / FEZ_SAMPLE_RATE);
  char m[224];                                                         /* the longest message (214) fits, so gcc sees no truncation; desk_say cuts it to fit */
  if (bad) snprintf(m, sizeof m, "RECORDING FAILED: DISK FULL OR UNWRITABLE");
  else snprintf(m, sizeof m, "%s %d:%02d to FEZ/recordings/%s%s", full ? "4 GB, THE MOST A WAV HOLDS: SAVED" : "SAVED", secs / 60, secs % 60, rec_file, drops ? " (SOME SAMPLES LOST)" : "");
  desk_say(&desk, m); desk.msg_until = desk.now_ms + 8000;
}

/* Once a pass of the main loop: start or stop a take when asked (Ctrl+T, the handheld Menu), and move what the audio thread
   has queued into the file. */
void rec_tick(void) {
  if (desk.rec_toggle) { desk.rec_toggle = 0; if (desk.recording) rec_stop(); else rec_start(); }
  if (desk.recording) {
    if (rec_drain() != 0) rec_stop();                       /* the disk failed, or the file reached 4 GB: stop rather than keep losing audio */
    else desk.rec_secs = (double)wav.frames / FEZ_SAMPLE_RATE;
  }
}

/* ---------------------------------------------------------------- the audio device

   The output device is opened by name (the one chosen on the F2 page), or SDL's default when the name is "" or that device
   is not there. Reopening closes the old one first; the synth carries on as if nothing happened. */
double buffer_secs;                    /* how long one audio buffer lasts (512 frames by default: 10.7 ms), for the load meter */

int open_audio(const char *name) {
  SDL_AudioSpec want, have;
  SDL_zero(want);
  want.freq = FEZ_SAMPLE_RATE; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = (Uint16)desk.setup.audio_buf;   /* from setup.txt, a power of two (F2 page) */ want.callback = audio_cb;
  if (dev) SDL_CloseAudioDevice(dev);
  dev = name && name[0] ? SDL_OpenAudioDevice(name, 0, &want, &have, 0) : 0;   /* 0 for "allowed changes": SDL converts if the hardware differs from our request */
  int ok = dev != 0 || !(name && name[0]);
  if (!dev) dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);                /* not there (unplugged?): the system's default */
  if (!dev) { buffer_secs = (double)want.samples / want.freq; return -1; }      /* (the load meter divides by it, so keep it sane) */
  buffer_secs = (double)have.samples / have.freq;
  SDL_PauseAudioDevice(dev, 0);                                                /* start playing */
  return ok ? 0 : 1;                                                           /* 1: playing, but on the default instead */
}

/* The speed test (F2 page, handheld Menu). Renders a fixed workload, the heaviest example patch, on a second synth and
   reports how many times faster than real time it ran: 1.0 means a patch of that weight only just plays, 20 means it uses
   a twentieth of the machine. The score is for comparing machines, so it is the same work every time: the same patch, the
   same seed. The audio is paused so the callback does not share the CPU with the test. Stops after BENCH_SECONDS of
   audio or BENCH_WALL seconds of waiting, whichever comes first, so a very slow machine is not stuck here. */
#define BENCH_PATCH   "Grainkrell"
#define BENCH_SECONDS 4.0
#define BENCH_WALL    6.0
#define BENCH_CHUNK   (FEZ_SAMPLE_RATE / 4)         /* a quarter second per call */
static FezSynth bench_synth;                        /* about 8 MB, but never touched (so never paged in) until the test runs */
void run_bench(void) {
  static float out[BENCH_CHUNK];
  int patch = 0;
  for (int i = 0; i < PATCH_COUNT; i++) if (!strcmp(PATCH_TABLE[i].name, BENCH_PATCH)) patch = i;
  desk.bench_req = 0;
  SDL_PauseAudioDevice(dev, 1);
  fez_init(&bench_synth, 12345);
  fez_load_patch(&bench_synth, patch);
  fez_render(&bench_synth, out, BENCH_CHUNK);       /* 1) a first block that is not timed: a patch load clears rings and is slow once */
  double freq = (double)SDL_GetPerformanceFrequency();
  Uint64 t0 = SDL_GetPerformanceCounter();
  double audio = 0, wall = 0;
  while (audio < BENCH_SECONDS && wall < BENCH_WALL) {   /* 2) time the rest, a chunk at a time */
    fez_render(&bench_synth, out, BENCH_CHUNK);
    audio += (double)BENCH_CHUNK / FEZ_SAMPLE_RATE;
    wall = (double)(SDL_GetPerformanceCounter() - t0) / freq;
  }
  SDL_PauseAudioDevice(dev, 0);
  desk.bench_score = wall > 0 ? audio / wall : 0;
  char m[48]; snprintf(m, sizeof m, "SPEED TEST: %.1fX REAL TIME", desk.bench_score);
  desk_say(&desk, m);
  fprintf(stderr, "speed test (%s): %.2fx real time\n", BENCH_PATCH, desk.bench_score);
}

/* The audio lock: held by the main thread while it changes the synth, so the callback never sees a change half made.
   The Patches tab also lets go of it around its disk calls (see disk_begin in tab_patches.c). They are only ever called
   from inside a locked key handler, so the lock is always held when audio_unlock runs. (The one exception, the patch named on
   the command line, loads before the audio opens: dev is still 0 then, and SDL ignores both calls on device 0.) */
void audio_unlock(void) { SDL_UnlockAudioDevice(dev); }
void audio_lock(void) { SDL_LockAudioDevice(dev); }

void close_audio(void) { SDL_CloseAudioDevice(dev); dev = 0; }
