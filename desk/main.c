/* SDL2 front end for the desktop app (macOS, Linux). It owns the window, the audio device and the keyboard.
   Everything musical is in core/, and every screen is in desk/ (plain C that draws into a pixel array).

   Threads: SDL calls audio_cb on its own thread, which calls fez_render. Anything that CHANGES the synth from the main
   thread (keys, buttons, sticks, the per-frame tick) holds SDL_LockAudioDevice, which pauses the callback for the moment it
   takes. Drawing only READS the synth and runs without the lock, so the sound never waits for the screen (see the main loop).

   The window is drawn pixel by pixel into `pixels` and uploaded as one texture per frame. On a high-density
   display the window is measured in points, so SDL stretches the picture by a whole number and it stays sharp.

   `fez --brick` runs the handheld version: a picture of at least 256x192 scaled up by a whole number (desk_hand_size), the same screens, and the controls of the
   TrimUI Brick (see pad.c). A game controller works; so does the keyboard, standing in for the buttons (see key_to_button).
   Ctrl+F and --fullscreen work in both, so the handheld can be shown on a projector with a gamepad. */
#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "desk.h"
#include "pad.h"
#include "userpatch.h"
#include "wavrec.h"
#include "midi.h"
#include "osc.h"
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)      /* Windows' mkdir takes no permission bits */
#endif
#include <time.h>

static FezSynth synth;                    /* about 8 MB (the buffer device is 5.8 MB, the delay 2.3 MB), so static rather than on the stack */
static Desk desk;
static Pad pad;
static int brick_mode;                    /* --brick: the handheld UI (256x192 or a little more), driven by buttons */
static SDL_AudioDeviceID dev;
static float scope_ring[2 * SCOPE_RING];  /* the last SCOPE_RING output frames, interleaved left and right, for the scope tab */
static volatile unsigned scope_head;      /* total frames written; the newest is at (scope_head - 1) % SCOPE_RING */
static volatile float out_peak;           /* recent output level, for the scope's header */
/* The load meter. The audio thread times itself: how long one callback takes, divided by how long the buffer it filled lasts.
   At 1.0 the synth only just meets its deadline; above that the audio crackles. Published to the main thread as plain
   volatile numbers (a torn read of a float only ever shows a slightly stale meter, so no lock is needed). */
static volatile float cpu_avg, cpu_peak;
static volatile int clip_left;            /* samples left to show the CLIP flag; reset to one second at every full-scale sample */
#define CPU_SMOOTH 0.05                   /* weight of each new reading in the average: about a fifth of a second */
#define CPU_PEAK_HOLD 3.0                 /* seconds the worst reading is kept */
/* Recording the output (stereo). The audio thread must never touch the disk, so it drops each finished sample into a ring buffer and the
   main thread (which runs every 16 ms or so) empties the ring into the WAV file. The ring holds about 1.4 s of stereo, far more than the
   main loop ever lags. head is written only by the audio thread, tail only by the main thread, so no lock is needed. */
#define REC_RING (1 << 17)
static float rec_ring[REC_RING];                            /* interleaved left, right: a frame is two entries, so head and tail always move by 2 */
static SDL_atomic_t rec_head, rec_tail, rec_drops;
static volatile int rec_on;
static WavRec wav;
static char home_fez[400];                /* "~/FEZ/": where recordings and patches live ("" if there is no home folder) */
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

/* Move whatever the audio thread has queued into the file. Called often from the main loop; returns 0 unless the disk failed. */
static int rec_drain(void) {
  int ok = 0;
  unsigned t = (unsigned)SDL_AtomicGet(&rec_tail), h = (unsigned)SDL_AtomicGet(&rec_head);   /* unsigned: see audio_cb */
  while (t != h) {
    unsigned n = h - t, start = t & (REC_RING - 1);
    if (n > REC_RING - start) n = REC_RING - start;          /* stop at the end of the ring; the next pass takes the wrapped part */
    if (wavrec_write(&wav, rec_ring + start, (int)(n / 2)) != 0) ok = -1;          /* n counts floats; a frame is two */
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
  for (const char *c = desk.loaded_name; *c && k < sizeof name - 1; c++) if (userpatch_name_char_ok((unsigned char)*c)) name[k++] = *c;   /* (blank) becomes blank */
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
  snprintf(m, sizeof m, "RECORDING to %s (%s stops)", rec_file, desk.handheld ? "Menu" : "Ctrl+T");
  desk_say(&desk, m); desk.msg_until = desk.now_ms + 3000;
}

static void rec_stop(void) {
  SDL_LockAudioDevice(dev); rec_on = 0; SDL_UnlockAudioDevice(dev);     /* after this the audio thread no longer touches the ring */
  int bad = rec_drain();
  unsigned long frames = wav.frames; int drops = SDL_AtomicGet(&rec_drops);
  if (wavrec_stop(&wav) != 0) bad = -1;
  desk.recording = 0;
  int secs = (int)(frames / FEZ_SAMPLE_RATE);
  char m[200];
  if (bad) snprintf(m, sizeof m, "RECORDING FAILED: DISK FULL OR UNWRITABLE");
  else snprintf(m, sizeof m, "SAVED %d:%02d to FEZ/recordings/%s%s", secs / 60, secs % 60, rec_file, drops ? " (SOME SAMPLES LOST)" : "");
  desk_say(&desk, m); desk.msg_until = desk.now_ms + 8000;
}

/* ---------------------------------------------------------------- the audio device and the F2 setup page

   The output device is opened by name (the one chosen on the F2 page), or SDL's default when the name is "" or that device
   is not there. Reopening closes the old one first; the synth carries on as if nothing happened. */
static double buffer_secs;                    /* how long one audio buffer lasts (512 frames by default: 10.7 ms), for the load meter */

static int open_audio(const char *name) {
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

static char setup_path[440];                  /* ~/FEZ/setup.txt ("" if there is no home folder) */

static void setup_save(void) {
  if (!setup_path[0]) return;
  char text[2048];
  int n = setup_write(&desk.setup, text, sizeof text);
  FILE *f = fopen(setup_path, "wb");
  if (!f || fwrite(text, 1, (size_t)n, f) != (size_t)n) desk_say(&desk, "CANNOT SAVE SETUP.TXT");
  if (f) fclose(f);
}

static void setup_load(void) {
  char text[2048] = "";
  FILE *f = setup_path[0] ? fopen(setup_path, "rb") : NULL;
  if (!f) return;                                                              /* first run: the defaults stand */
  size_t n = fread(text, 1, sizeof text - 1, f);
  text[n] = '\0';
  fclose(f);
  setup_read(&desk.setup, text);
}

/* Listen for OSC on the saved port and send to the saved host and port (port 0 stops either), and tell the F2 page how it
   went. */
static void osc_start(void) {
  osc_out_close();
  desk.osc_out_state = 0;
  if (desk.setup.osc_out_port) {
    desk.osc_out_state = osc_out_open(desk.setup.osc_out_host, desk.setup.osc_out_port) == 0 ? 1 : -1;
    if (desk.osc_out_state < 0) fprintf(stderr, "osc: cannot send to %s:%d\n", desk.setup.osc_out_host, desk.setup.osc_out_port);
  }
  osc_close();
  desk.osc_state = 0;
  if (!desk.setup.osc_port) return;
  desk.osc_state = osc_open(desk.setup.osc_port) == 0 ? 1 : -1;
  if (desk.osc_state < 0) fprintf(stderr, "osc: cannot listen on 127.0.0.1:%d\n", desk.setup.osc_port);
}

/* The F2 page asks for the device lists when it opens ... */
static void setup_scan(Desk *d) {
  int n = SDL_GetNumAudioDevices(0);                                           /* 0: outputs (1 would be inputs) */
  d->n_audio = 0;
  for (int i = 0; i < n && d->n_audio < SETUP_DEVS; i++) {
    const char *name = SDL_GetAudioDeviceName(i, 0);
    if (name) snprintf(d->audio_names[d->n_audio++], SETUP_NAME, "%s", name);
  }
  d->n_midi = midi_list(d->midi_names, SETUP_DEVS);
}

/* ... and tells us when something changed. The page is drawn and driven with the audio locked (desk_key), but the device
   must be closed and opened without the lock held, because closing waits for the audio thread to finish. */
static int setup_pending = -1;                /* what to apply after the key has been handled, or -1 */
static void setup_apply(Desk *d, int what) { (void)d; if (setup_pending < what) setup_pending = what; }

static void setup_do(void) {
  int what = setup_pending;
  setup_pending = -1;
  if (what == SETUP_AUDIO) {
    int r = open_audio(desk.setup.audio);
    if (r < 0) { fprintf(stderr, "audio: %s\n", SDL_GetError()); desk_say(&desk, "CANNOT OPEN THAT OUTPUT"); setup_save(); return; }
    desk_say(&desk, r ? "THAT OUTPUT IS NOT THERE: USING THE DEFAULT" : "OUTPUT CHANGED");
  } else if (what == SETUP_MIDI) {
    if (!desk.setup.midi[0]) { midi_close(); desk_say(&desk, "MIDI OFF"); }
    else desk_say(&desk, midi_open(desk.setup.midi) == 0 ? "LISTENING TO MIDI" : "CANNOT OPEN THAT MIDI INPUT");
  } else if (what == SETUP_OSC) osc_start();             /* (no message: the page shows "listening" or "in use" beside the port) */
  setup_save();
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
static void run_bench(void) {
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

/* The system clipboard, for the editor's copy, cut and paste. */
static void clip_set(const char *text) { SDL_SetClipboardText(text); }
static int clip_get(char *buf, int max) {
  char *t = SDL_GetClipboardText();
  if (!t) return 0;
  snprintf(buf, (size_t)max, "%s", t);
  SDL_free(t);
  return (int)strlen(buf);
}

/* The keyboard device plays by where a key IS, not what it types, so a French or German keyboard has the same piano under
   the fingers. SDL scancodes name physical positions (named after a US keyboard). 0 means "not a note key". */
static int note_key_char(SDL_Scancode sc) {
  if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return 'a' + (int)(sc - SDL_SCANCODE_A);
  if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return '1' + (int)(sc - SDL_SCANCODE_1);
  return 0;
}

/* SDL key codes to the desk's: specials get their own codes; letters and symbols stay as lower-case ASCII. */
static int translate_key(SDL_Keycode k) {
  switch (k) {
    case SDLK_UP: return KEY_UP;         case SDLK_DOWN: return KEY_DOWN;
    case SDLK_LEFT: return KEY_LEFT;     case SDLK_RIGHT: return KEY_RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return KEY_ENTER;
    case SDLK_ESCAPE: return KEY_ESC;    case SDLK_BACKSPACE: return KEY_BACKSPACE;
    case SDLK_TAB: return KEY_TAB;       case SDLK_DELETE: return KEY_DELETE;
    case SDLK_F1: return KEY_F1;         case SDLK_F2: return KEY_F2;
    case SDLK_F3: return KEY_F3;         case SDLK_F4: return KEY_F4;
    case SDLK_F5: return KEY_F5;         case SDLK_F6: return KEY_F6;
    case SDLK_F7: return KEY_F7;         case SDLK_F8: return KEY_F8;
    case SDLK_F9: return KEY_F9;
    default: return k > 32 && k < 127 ? (int)k : KEY_NONE;
  }
}

/* On Apple machines (macOS, and an iPad's keyboard) Command does what Ctrl does, so Cmd+S saves as a Mac user expects;
   Ctrl still works too. Elsewhere the Windows/Super key is left alone: window managers take it for themselves.
   (Cmd+Tab, Cmd+Q, Cmd+H and Cmd+M never get here: macOS and SDL's own app menu take them first.) */
#ifdef __APPLE__
#define CTRL_KEYS (KMOD_CTRL | KMOD_GUI)
#else
#define CTRL_KEYS KMOD_CTRL
#endif

static int translate_mods(Uint16 m) {
  return ((m & KMOD_SHIFT) ? MOD_SHIFT : 0) | ((m & CTRL_KEYS) ? MOD_CTRL : 0) | ((m & KMOD_ALT) ? MOD_ALT : 0);
}

/* The TrimUI Brick's slide switch is not a button SDL can see: it is a GPIO pin the kernel shows as a file holding "1"
   (slid down) or "0". The launch scripts name that file in FEZ_SWITCH; with no FEZ_SWITCH there is no switch.
   Returns 1 or 0, or -1 if the file cannot be read. */
#define SWITCH_POT 4                 /* MP4: the sticks use MP0..MP3, so on the handheld nothing else moves this one */
static int read_switch(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return -1;
  int c = fgetc(f);
  fclose(f);
  return c == '1' ? 1 : c == '0' ? 0 : -1;
}

/* The Brick's buttons on a computer keyboard, for working on the handheld UI at a desk. BTN_COUNT means "not a button".
   Layout: arrows = D-pad; X Z = A B (X is the right-hand one, as on the device); S A = X Y; Q W E R = L1 L2 R2 R1 (the order of a controller's shoulders);
   Return = Start; Shift = Select; Esc = Menu; - and = volume. */
static Button key_to_button(SDL_Keycode k) {
  switch (k) {
    case SDLK_UP: return BTN_UP;       case SDLK_DOWN: return BTN_DOWN;
    case SDLK_LEFT: return BTN_LEFT;   case SDLK_RIGHT: return BTN_RIGHT;
    case SDLK_x: return BTN_A;         case SDLK_z: return BTN_B;
    case SDLK_s: return BTN_X;         case SDLK_a: return BTN_Y;
    case SDLK_q: return BTN_L1;        case SDLK_w: return BTN_L2;     /* Q W E R lie in the order of a controller's shoulders: L1 L2 | R2 R1 */
    case SDLK_e: return BTN_R2;        case SDLK_r: return BTN_R1;
    case SDLK_RETURN: return BTN_START;
    case SDLK_LSHIFT: case SDLK_RSHIFT: return BTN_SELECT;
    case SDLK_ESCAPE: return BTN_MENU;
    case SDLK_EQUALS: case SDLK_VOLUMEUP: return BTN_VOLU;
    case SDLK_MINUS: case SDLK_VOLUMEDOWN: return BTN_VOLD;
    default: return BTN_COUNT;
  }
}

/* A game controller's buttons (the Brick shows up as one). SDL names buttons by position on an Xbox pad: A is the bottom
   one. The Brick is laid out like a Nintendo pad (A right, B bottom, X top, Y left), so its A and B arrive swapped. Measured on
   a real Brick, 25 Nov 2026 (A and B; X and Y assumed to follow). Swapping A with B and X with Y is therefore the default;
   the handheld Menu's "Swap A/B and X/Y" checkbox turns it off for a pad with the Xbox layout (desk.setup.pad_swap, saved in
   setup.txt), and so does FEZ_PAD_SWAP=0 at start. */
static Button controller_to_button(Uint8 b) {
  int swap = desk.setup.pad_swap;
  switch (b) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return BTN_UP;       case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return BTN_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return BTN_LEFT;   case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return BTN_RIGHT;
    case SDL_CONTROLLER_BUTTON_A: return swap ? BTN_B : BTN_A;  case SDL_CONTROLLER_BUTTON_B: return swap ? BTN_A : BTN_B;
    case SDL_CONTROLLER_BUTTON_X: return swap ? BTN_Y : BTN_X;  case SDL_CONTROLLER_BUTTON_Y: return swap ? BTN_X : BTN_Y;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return BTN_L1;  case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return BTN_R1;
    case SDL_CONTROLLER_BUTTON_START: return BTN_START;      case SDL_CONTROLLER_BUTTON_BACK: return BTN_SELECT;
    case SDL_CONTROLLER_BUTTON_GUIDE: return BTN_MENU;
    /* macOS keeps the Guide button (the one with the logo) for itself, so Menu is also on two buttons it leaves alone:
       a click of the right stick, which every modern pad has, and Share / Capture (SDL's MISC1) where there is one. */
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: case SDL_CONTROLLER_BUTTON_MISC1: return BTN_MENU;
    default: return BTN_COUNT;
  }
}

/* The margin round the desktop picture, in points: on the iPad it keeps the screen's rounded corners off the text. */
#ifdef __IPHONEOS__
#define INSET 10
#else
#define INSET 0
#endif

/* Touch screens (the iPad; any touch screen SDL reports): fingers move the modulation pots. A finger on the left half of the
   screen moves MP0 (across) and MP1 (up and down), one on the right half MP2 and MP3, so two fingers reach all four.
   A drag is relative, like a trackpad: the pots move by how far the finger travels from where it landed (a fifth of the
   screen's height is half the pot's range, which runs -32767..32767 like a stick's) and stay where they are when it lifts, so the next drag carries on from there.
   The exception is the STICKS tab, where a left finger is a stick that plays notes: there it goes through
   desk_gamepad_axis as a real gamepad's stick would, and springs back to the centre on release (which ends the note). */
typedef struct { int on, stick; SDL_FingerID id; float x0, y0; int pot_x, pot_y; } TouchDrag;
static TouchDrag touch_drag[2];                   /* [0] the left half, [1] the right half; one finger each */

/* Trails: where each finger has been in the last TRAIL_MS, drawn over the finished picture as dots, magenta for the left
   half's finger and cyan for the right's, that shrink and fade with age, so a drag leaves a short comet tail and the tail fades out after the finger lifts.
   Each half of the screen keeps a ring of its last TRAIL_N touch points, in 0..1 of the window like SDL's touch events.
   ponytail: a fixed ring per half; a very fast drag that sends more than TRAIL_N points in TRAIL_MS loses the oldest early */
#define TRAIL_MS 300
#define TRAIL_N  64
typedef struct { float x, y; Uint32 t; int start; } TrailPoint;     /* start: a finger's first point (no line from the one before) */
static TrailPoint trail[2][TRAIL_N];
static int trail_next[2];                                             /* where the next point goes in each ring */

static void trail_add(int s, float x, float y, int start) {
  trail[s][trail_next[s]] = (TrailPoint){ x, y, SDL_GetTicks() | 1, start };   /* | 1: t 0 means "empty slot" */
  trail_next[s] = (trail_next[s] + 1) % TRAIL_N;
}

/* Draw the trails over the picture. w and h are the renderer's size in its own units (the window's, or the handheld's logical
   picture), which the 0..1 touch positions are scaled to. Steps: walk each ring from oldest to newest; skip points older than
   TRAIL_MS; join each point to the one before with dots every few units (touch events come in jumps, and a dotted line keeps
   the trail whole); each dot's size and opacity fall with its age. */
static void trail_draw(SDL_Renderer *ren, int w, int h, Uint32 now) {
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);             /* so the alpha below fades the dots over the picture */
  float big = h / 60.0f;                                              /* a fresh dot: about 13 points on an iPad's 768 */
  for (int s = 0; s < 2; s++) {
    uint32_t c = gfx_colour(s == 0 ? COL_MAG : COL_CYN);               /* left half magenta, right half cyan */
    const TrailPoint *prev = NULL;
    for (int k = 0; k < TRAIL_N; k++) {
      const TrailPoint *p = &trail[s][(trail_next[s] + k) % TRAIL_N];  /* oldest first */
      if (!p->t || now - p->t >= TRAIL_MS) { prev = NULL; continue; }
      float life = 1.0f - (float)(now - p->t) / TRAIL_MS;              /* 1 just touched, 0 gone */
      SDL_SetRenderDrawColor(ren, (c >> 16) & 255, (c >> 8) & 255, c & 255, (Uint8)(200 * life));
      float x1 = p->x * w, y1 = p->y * h, x0 = x1, y0 = y1;
      if (prev && !p->start) { x0 = prev->x * w; y0 = prev->y * h; }
      float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
      int steps = 1 + (int)(len / 3);                                   /* a dot every 3 units along the segment */
      float size = 2 + big * life;
      for (int i = 1; i <= steps; i++) {
        float x = x0 + (x1 - x0) * i / steps, y = y0 + (y1 - y0) * i / steps;
        SDL_Rect r = { (int)(x - size / 2), (int)(y - size / 2), (int)size, (int)size };
        SDL_RenderFillRect(ren, &r);
      }
      prev = p;
    }
  }
}

static void touch_event(SDL_Window *win, const SDL_TouchFingerEvent *f, Uint32 type) {
  /* 1) only real touch screens: a Mac trackpad also sends finger events (as "indirect" touches), and those must not move pots */
  if (SDL_GetTouchDeviceType(f->touchId) != SDL_TOUCH_DEVICE_DIRECT) return;
  /* 2) find the drag: a new finger takes its half if that half is free, and notes the pots' values as its starting point;
        a moving or lifted finger is looked up by its id */
  int s = -1;
  SDL_LockAudioDevice(dev);
  if (type == SDL_FINGERDOWN) {
    s = f->x < 0.5f ? 0 : 1;
    if (touch_drag[s].on) { SDL_UnlockAudioDevice(dev); return; }   /* a second finger on the same half is ignored */
    int stick = s == 0 && desk.layouts[desk.layout].tab[desk.focus] == TAB_STICKS;   /* decided once, so a drag keeps its kind */
    touch_drag[s] = (TouchDrag){ 1, stick, f->fingerId, f->x, f->y,
                                 fez_reg_read(&synth, REG_MP0 + 2 * s), fez_reg_read(&synth, REG_MP0 + 2 * s + 1) };
  } else {
    for (int i = 0; i < 2; i++) if (touch_drag[i].on && touch_drag[i].id == f->fingerId) s = i;
    if (s < 0) { SDL_UnlockAudioDevice(dev); return; }
  }
  TouchDrag *t = &touch_drag[s];
  trail_add(s, f->x, f->y, type == SDL_FINGERDOWN);             /* the picture's trail (drawn each frame by trail_draw) */
  /* 3) how far the finger has moved since it landed, in units of `reach`. SDL gives positions as 0..1 of the window's width
        and height, so both are turned into pixels first, which keeps the same distance worth the same both ways. */
  int w, h;
  SDL_GetWindowSize(win, &w, &h);
  float reach = h / 5.0f;
  float dx = (f->x - t->x0) * w / reach, dy = (f->y - t->y0) * h / reach;   /* screen y grows downwards */
  if (type == SDL_FINGERUP) t->on = 0;
  if (t->stick) {
    /* 4a) the STICKS tab: a stick, -32767..32767 with a full push at `reach`; lifting the finger sends the centre */
    int rx = 0, ry = 0;
    if (type != SDL_FINGERUP) {
      rx = (int)(32767 * (dx < -1 ? -1 : dx > 1 ? 1 : dx));
      ry = (int)(32767 * (dy < -1 ? -1 : dy > 1 ? 1 : dy));   /* down is positive, as a gamepad's Y; desk_gamepad_axis flips it */
    }
    desk_gamepad_axis(&desk, 0, rx);
    desk_gamepad_axis(&desk, 1, ry);
  } else if (type != SDL_FINGERUP) {
    /* 4b) anywhere else: the starting values plus the movement (up raises the pot); fez_set_pot keeps them in -32767..32767.
           Lifting the finger changes nothing. */
    fez_set_pot(&synth, 2 * s,     t->pot_x + (int)(dx * 32767));
    fez_set_pot(&synth, 2 * s + 1, t->pot_y - (int)(dy * 32767));
  }
  SDL_UnlockAudioDevice(dev);
}

/* Ctrl+F: full screen on the desktop the window is on, or back to a window. (The handheld's picture then grows to the
   largest whole-number scale that fits: desk_hand_size, worked out every frame from the window's size.) */
static void toggle_fullscreen(SDL_Window *win) {
  SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

int main(int argc, char **argv) {
  /* Arguments, in any order: --brick for the handheld UI, --fullscreen to start full screen (the live USB image does), and a
     patch file to load at start (fez my.fez). */
  const char *patch_arg = NULL;
  int start_fullscreen = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--brick")) brick_mode = 1;
    else if (!strcmp(argv[i], "--fullscreen")) start_fullscreen = 1;
    else if (argv[i][0] != '-') patch_arg = argv[i];
    /* other "-" options (macOS adds -psn_... when launched from Finder) are ignored */
  }
#ifdef __IPHONEOS__
  start_fullscreen = 1;   /* the iPad: SDL hides iOS's status bar (clock, battery) only over a full-screen window */
#endif
  if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
#ifdef __IPHONEOS__
  /* iOS sorts apps' sound into "categories". SDL's default, ambient, is silenced by the ring/silent switch and stops when the
     app leaves the screen; "playback" is the one for instruments: it ignores the switch and keeps sounding in the background
     (with UIBackgroundModes audio in the app's Info.plist). It must be set before the audio opens. */
  SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");
#endif
  /* 1024x600 is the Raspberry Pi LCD; the window can be resized, or taken full screen with Ctrl+F */
  SDL_Window *win = NULL;
  int win_w = 1024, win_h = brick_mode ? 768 : 600;          /* the handheld's is 4 x 256x192; 1024x600 is the Pi LCD */
  Uint32 win_flags = SDL_WINDOW_RESIZABLE;
#ifdef __linux__
  SDL_Rect screen;
  if (start_fullscreen && SDL_GetDisplayBounds(0, &screen) == 0)
    /* --fullscreen on Linux: a borderless window exactly the size of the screen. (Asking SDL for full screen does nothing under X
       with no window manager, which is how the live USB image runs; a window placed by hand needs no manager to honour it.) */
    win = SDL_CreateWindow("FEZ", screen.x, screen.y, screen.w, screen.h, SDL_WINDOW_BORDERLESS);
#else
  /* --fullscreen elsewhere: the system's own full screen, as Ctrl+F gives. A borderless window the size of the screen is not
     enough on macOS: the menu bar and the Dock stay on top of it. */
  if (start_fullscreen) win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
  if (!win) win = SDL_CreateWindow("FEZ", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, win_flags);
  SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
  if (!win || !ren) { fprintf(stderr, "window: %s\n", SDL_GetError()); SDL_Quit(); return 1; }
  if (brick_mode) SDL_RenderSetIntegerScale(ren, SDL_TRUE);  /* the handheld's picture is scaled by whole numbers only (desk_hand_size) */

  fez_init(&synth, (uint32_t)SDL_GetTicks() | 1);            /* seed the random generator from the clock */
  desk_init(&desk, &synth);
  desk.has_switch = getenv("FEZ_SWITCH") != NULL;              /* set by the KNULLI launch script only (see read_switch) */
  if (brick_mode) { desk_set_handheld(&desk); pad_init(&pad, &desk); }
  else pad_palette_init(&pad, &desk);                        /* the desktop uses only the pad's palette of words (F3 in the editor) */
  desk.scope = scope_ring; desk.scope_head = &scope_head;
  desk.clip_set = clip_set; desk.clip_get = clip_get;
  {                                                           /* one visible folder: ~/FEZ/patches/ and ~/FEZ/recordings/ (easy to find, back up and share) */
#ifdef _WIN32
    const char *home = getenv("USERPROFILE");              /* C:\Users\<name>: Windows has no HOME. Forward slashes work in Windows paths. */
#else
    const char *home = getenv("HOME");
#endif
#ifdef __IPHONEOS__
    /* On an iPad HOME is the app's private container; only its Documents folder is shown in the Files app (once the app's Info.plist
       sets UIFileSharingEnabled), so the FEZ folder goes there. */
    const char *under = "%s/Documents/FEZ/";
#else
    const char *under = "%s/FEZ/";
#endif
    if (home && home[0] && snprintf(home_fez, sizeof home_fez, under, home) < (int)sizeof home_fez) {
      char sub[512];
      mkdir(home_fez, 0755);
      snprintf(sub, sizeof sub, "%srecordings/", home_fez); mkdir(sub, 0755);
      snprintf(sub, sizeof sub, "%spatches/", home_fez);
      int fresh = mkdir(sub, 0755) == 0;                      /* 0 only if the folder did not exist yet */
      snprintf(desk.pat.dir, sizeof desk.pat.dir, "%s", sub);
      if (fresh) {                                            /* first run with this folder: copy patches saved in the old hidden one (kept, not deleted) */
        char *old = SDL_GetPrefPath("fez", "patches");        /* ~/Library/Application Support/fez/patches/ (macOS), ~/.local/share/fez/patches/ (Linux) */
        if (old) { userpatch_import(old, sub); SDL_free(old); }
      }
      desk_patches_refresh(&desk);
      snprintf(setup_path, sizeof setup_path, "%ssetup.txt", home_fez);
    }
  }

  /* The saved setup: the F2 page's choices (the page is desktop only) and the handheld's pad swap, then the devices they name.
     The handheld saves through setup_apply too (SETUP_SAVE, from its Menu). FEZ_PAD_SWAP, if set, overrides the saved swap. */
  desk.setup_apply = setup_apply; setup_load();
  if (!brick_mode) desk.setup_scan = setup_scan;
  { const char *e = getenv("FEZ_PAD_SWAP"); if (e) desk.setup.pad_swap = e[0] != '0'; }
  if (patch_arg) desk_patches_load_path(&desk, patch_arg);   /* before the audio starts, so the first sound is the patch's */
  /* No usable output (e.g. a Pi with two HDMI ports where the default will not open) is not fatal: start silent, so the
     user can pick a device on the F2 page. SDL calls on device 0 do nothing, so the rest of the app runs unchanged. */
  if (open_audio(desk.setup.audio) < 0) {
    fprintf(stderr, "audio: %s\n", SDL_GetError());
    desk_say(&desk, brick_mode ? "NO AUDIO OUTPUT" : "NO AUDIO OUTPUT (F2 TO CHOOSE ONE)"); desk.msg_until = desk.now_ms + 8000;
  }
  if (desk.setup.midi[0] && midi_open(desk.setup.midi) != 0)               /* (no F2 page in brick mode: the desktop app chooses) */
    desk_say(&desk, brick_mode ? "THE SAVED MIDI INPUT IS NOT THERE" : "THE SAVED MIDI INPUT IS NOT THERE (F2 TO CHOOSE)");

  osc_start();                                               /* OSC from programs on this machine, on the saved port */
  double lock_peak = 0, lock_left = 0;                       /* the longest the per-frame tick held the audio lock lately, and how long to keep it */
  uint32_t *pixels = NULL; SDL_Texture *tex = NULL; int pw = 0, ph = 0;
  if (!brick_mode) SDL_StartTextInput();                     /* printable characters arrive as SDL_TEXTINPUT (the handheld has no typing) */
  if (brick_mode) for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_IsGameController(i)) SDL_GameControllerOpen(i);
  /* (the desktop opens and counts gamepads as their SDL_CONTROLLERDEVICEADDED events arrive: SDL sends one for each pad
     already plugged in at start too) */

  Uint32 last_frame = SDL_GetTicks();
#ifdef __IPHONEOS__
  /* iOS sends a hardware key's press and release but never repeats it, so held arrows and Backspace would step once. We make
     the repeats ourselves: the last key pressed (not a modifier) is kept, and while it is down a copy marked as a repeat is
     put back into SDL's queue, after REP_DELAY ms and then every REP_EVERY ms, as macOS and Linux would. */
  enum { REP_DELAY = 400, REP_EVERY = 40 };
  SDL_Event rep = { 0 };                                      /* the held key's press; rep.type 0 = none held */
  Uint32 rep_at = 0;                                          /* when the next repeat is due */
#endif
  while (!desk.quit) {
    SDL_Event ev;
    int got = SDL_WaitEventTimeout(&ev, 16);
    while (got) {
#ifdef __IPHONEOS__
      if (!brick_mode && ev.type == SDL_KEYDOWN && !ev.key.repeat &&
          !(ev.key.keysym.scancode >= SDL_SCANCODE_LCTRL && ev.key.keysym.scancode <= SDL_SCANCODE_RGUI)) {
        rep = ev; rep_at = SDL_GetTicks() + REP_DELAY;
      } else if ((ev.type == SDL_KEYUP && ev.key.keysym.scancode == rep.key.keysym.scancode) ||
                 (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST)) {
        rep.type = 0;
      }
      /* Typed text reaches SDL on iOS only through a hidden text field that holds the keyboard focus. SDL loses that focus
         without telling us: asked for at start-up, before the window is on screen, it is noted as on but never taken, and when
         iOS hides its keyboard (the app leaving the screen, say) SDL turns typing off. Keys still arrive, so navigation works
         and only typing dies. So: when FEZ comes back to the front, ask again from scratch (off, then on) ... */
      if (!brick_mode && ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
        SDL_StopTextInput(); SDL_StartTextInput();
      }
#endif
      if (ev.type == SDL_QUIT) desk.quit = 1;
      else if (ev.type == SDL_KEYDOWN && (ev.key.keysym.mod & CTRL_KEYS) && ev.key.keysym.sym == SDLK_m) {
        if (!ev.key.repeat) { desk.setup.mono = (desk.setup.mono + 1) % GFX_MONO_MODES; setup_apply(&desk, SETUP_SAVE); }   /* Ctrl+M: colour, white, amber, green */
      } else if (brick_mode && ev.type == SDL_KEYDOWN && (ev.key.keysym.mod & CTRL_KEYS) && ev.key.keysym.sym == SDLK_f) {
        if (!ev.key.repeat) toggle_fullscreen(win);             /* Ctrl+F, as on the desktop (F is not a button, so nothing else is lost) */
      } else if (brick_mode && (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP)) {          /* the keyboard standing in for the buttons */
        Button b = key_to_button(ev.key.keysym.sym);
        if (b != BTN_COUNT) { SDL_LockAudioDevice(dev); pad_button(&pad, b, ev.type == SDL_KEYDOWN); SDL_UnlockAudioDevice(dev); }
      } else if (brick_mode && (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP)) {
        /* A release goes to the button its press went to, even if the mapping changed in between: ticking "Swap A/B and X/Y"
           with A would otherwise send that A's release as B, leaving A held, and the next A would look like a key repeat. */
        static Button pressed_as[SDL_CONTROLLER_BUTTON_MAX];
        Uint8 cb = ev.cbutton.button;
        Button b = cb < SDL_CONTROLLER_BUTTON_MAX ? controller_to_button(cb) : BTN_COUNT;
        if (b != BTN_COUNT && ev.type == SDL_CONTROLLERBUTTONDOWN) pressed_as[cb] = b;
        else if (b != BTN_COUNT) b = pressed_as[cb];
        if (b != BTN_COUNT) { SDL_LockAudioDevice(dev); pad_button(&pad, b, ev.type == SDL_CONTROLLERBUTTONDOWN); SDL_UnlockAudioDevice(dev); }
      } else if (brick_mode && ev.type == SDL_CONTROLLERAXISMOTION &&
                 (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {   /* the lower shoulder buttons are analogue triggers: past halfway is a press */
        SDL_LockAudioDevice(dev);
        pad_button(&pad, ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? BTN_L2 : BTN_R2, ev.caxis.value > 16384);
        SDL_UnlockAudioDevice(dev);
      } else if (brick_mode && ev.type == SDL_CONTROLLERAXISMOTION && ev.caxis.axis <= SDL_CONTROLLER_AXIS_RIGHTY) {   /* the sticks are modulation pots MP0..MP3 (SDL numbers them 0 to 3, as pad_stick does) */
        SDL_LockAudioDevice(dev);
        pad_stick(&pad, ev.caxis.axis, ev.caxis.value);
        SDL_UnlockAudioDevice(dev);
      } else if (ev.type == SDL_FINGERDOWN || ev.type == SDL_FINGERMOTION || ev.type == SDL_FINGERUP) {   /* both UIs: fingers are sticks */
        touch_event(win, &ev.tfinger, ev.type);
      } else if (brick_mode && ev.type == SDL_CONTROLLERDEVICEADDED) {
        SDL_GameControllerOpen(ev.cdevice.which);
      } else if (brick_mode) {
        /* the other events (mouse, text) mean nothing on the handheld */
      } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {       /* the desktop: a gamepad plugged in shows the STICKS tab */
        if (SDL_GameControllerOpen(ev.cdevice.which)) desk.gamepads++;
      } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
        SDL_GameController *gc = SDL_GameControllerFromInstanceID(ev.cdevice.which);
        if (gc) { SDL_GameControllerClose(gc); desk.gamepads--; }
      } else if (ev.type == SDL_CONTROLLERAXISMOTION && ev.caxis.axis <= SDL_CONTROLLER_AXIS_RIGHTY) {   /* sticks: pots, or the STICKS tab's melody */
        SDL_LockAudioDevice(dev); desk_gamepad_axis(&desk, ev.caxis.axis, ev.caxis.value); SDL_UnlockAudioDevice(dev);
      } else if ((ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) &&
                 ev.cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP && ev.cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {   /* the D-pad: plays on STICKS */
        static const int BIT[4] = { DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT };           /* SDL's order: up, down, left, right */
        SDL_LockAudioDevice(dev);
        desk_gamepad_dpad(&desk, BIT[ev.cbutton.button - SDL_CONTROLLER_BUTTON_DPAD_UP], ev.type == SDL_CONTROLLERBUTTONDOWN);
        SDL_UnlockAudioDevice(dev);
      } else if (ev.type == SDL_CONTROLLERBUTTONDOWN && ev.cbutton.button <= SDL_CONTROLLER_BUTTON_Y) {   /* A B X Y, by SDL's names (an Xbox pad's labels) */
        SDL_LockAudioDevice(dev); desk_gamepad_button(&desk, ev.cbutton.button); SDL_UnlockAudioDevice(dev);
      } else if (ev.type == SDL_KEYDOWN) {                     /* (key repeats are wanted: held arrows keep stepping) */
        int mods = translate_mods(ev.key.keysym.mod), key = translate_key(ev.key.keysym.sym);
        if (ev.key.repeat && (key == KEY_LEFT || key == KEY_RIGHT)) mods |= MOD_REPEAT;   /* held: values step faster (only arrows, so nothing else sees it) */
        int nk = note_key_char(ev.key.keysym.scancode), played = 0;
        if (nk && !(mods & (MOD_CTRL | MOD_ALT))) {            /* on the KEYS tab a letter or digit plays a note (key repeats are swallowed there) */
          SDL_LockAudioDevice(dev);
          played = desk_note_key(&desk, nk, 1);
          SDL_UnlockAudioDevice(dev);
        }
        if (played) {
          /* a note key: nothing more to do (its text event will be ignored by the KEYS tab) */
        } else if ((mods & MOD_CTRL) && key == 'f') {
          toggle_fullscreen(win);
#ifdef __IPHONEOS__
        } else if (!mods && (ev.key.keysym.scancode == SDL_SCANCODE_LEFTBRACKET || ev.key.keysym.scancode == SDL_SCANCODE_RIGHTBRACKET)) {
          /* Plain [ and ] (pages, blocks): on a computer they arrive as text, but iOS never passed them on as text, so here
             they come from the key itself (by its place on the keyboard, as the piano keys do), and the text is ignored below. */
          char c = ev.key.keysym.scancode == SDL_SCANCODE_LEFTBRACKET ? '[' : ']';
          SDL_LockAudioDevice(dev);
          if (!pad_desk_text(&pad, c)) desk_text(&desk, c);
          SDL_UnlockAudioDevice(dev);
#endif
        } else if (ev.key.repeat && (mods & MOD_CTRL) && (key == '7' || key == '8' || key == '9' || key == '0')) {
          /* a held Ctrl+7..0 fires its pulser once, not at the key repeat rate */
        } else if (ev.key.repeat && key == KEY_ESC && (mods & MOD_SHIFT)) {
          /* a held Shift+Esc must not flicker the mute on and off */
        } else if (key != KEY_NONE && (key >= 256 || (mods & (MOD_CTRL | MOD_ALT)))) {
          /* Plain letters arrive as text instead, so shifted and non-US keyboards just work. */
          SDL_LockAudioDevice(dev);
          if (!pad_desk_key(&pad, key, mods)) desk_key(&desk, key, mods);   /* the palette, while it is open, takes the keys first */
          SDL_UnlockAudioDevice(dev);
        }
      } else if (ev.type == SDL_KEYUP) {
        int nk = note_key_char(ev.key.keysym.scancode);
        if (nk) { SDL_LockAudioDevice(dev); desk_note_key(&desk, nk, 0); SDL_UnlockAudioDevice(dev); }
      } else if (ev.type == SDL_DROPFILE) {
        /* A file dragged onto the window, or (macOS) a .fez double-clicked in Finder: Finder does not pass it as an
           argument but sends an "open file" message, which SDL delivers as a drop, also at start-up. */
        SDL_LockAudioDevice(dev); desk_patches_load_path(&desk, ev.drop.file); SDL_UnlockAudioDevice(dev);
        SDL_free(ev.drop.file);
        /* Bring the window forward. Without this, a launch by a Finder double-click or a drop on the app's icon left the window
           off screen for about 5 s while the sound already played (measured 26 Nov 2026: 5.5 s, and 0.5 s with this line). */
        SDL_RaiseWindow(win);
      } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
        SDL_LockAudioDevice(dev); desk_all_notes_off(&desk); SDL_UnlockAudioDevice(dev);   /* the key-ups will never arrive: do not leave a note hanging */
      } else if (ev.type == SDL_TEXTINPUT) {
        const char *t = ev.text.text;
        SDL_LockAudioDevice(dev);
        for (; *t; t++) {
#ifdef __IPHONEOS__
          if (*t == '[' || *t == ']') continue;                /* taken from the key press instead (see SDL_KEYDOWN) */
#endif
          if ((unsigned char)*t >= 32 && (unsigned char)*t < 127 && !pad_desk_text(&pad, *t)) desk_text(&desk, *t);
        }
        SDL_UnlockAudioDevice(dev);
      }
      got = SDL_PollEvent(&ev);
    }
#ifdef __IPHONEOS__
    if (!brick_mode && !SDL_IsTextInputActive()) SDL_StartTextInput();   /* ... and whenever SDL has turned typing off */
    if (rep.type && SDL_TICKS_PASSED(SDL_GetTicks(), rep_at)) {   /* a repeat is due: queue it, the next pass of the loop handles it */
      SDL_Event r = rep; r.key.repeat = 1;
      SDL_PushEvent(&r);
      rep_at = SDL_GetTicks() + REP_EVERY;
    }
#endif
    if (desk.bench_req == 2) run_bench();                      /* the speed test, a frame after it was asked for */
    if (setup_pending >= 0) setup_do();                        /* a change on the F2 page: reopen a device, save (without the lock) */
    {                                                          /* MIDI that arrived since the last pass. ponytail: up to 16 ms late (the loop's pace); a MIDI thread if notes feel late */
      unsigned char mb[512]; int n;
      while ((n = midi_read(mb, sizeof mb)) > 0) { SDL_LockAudioDevice(dev); desk_midi_bytes(&desk, mb, n); SDL_UnlockAudioDevice(dev); }
    }
    {                                                          /* OSC packets, the same way: one at a time, each under the lock */
      static unsigned char ob[1536]; int n, k = 0;             /* (bigger than any packet a local sender makes for two numbers; recv cuts a longer one short) */
      while (k++ < 256 && (n = osc_read(ob, sizeof ob)) > 0) {   /* at most 256 a frame, so a program flooding the port cannot freeze the screen */
        SDL_LockAudioDevice(dev); desk_osc_packet(&desk, ob, n); SDL_UnlockAudioDevice(dev);
      }
    }

    {                                                          /* the slide switch (only with the Menu's option on) */
      static Uint32 next = 0;
      static int was = -1;                                     /* the last reading; -1: none yet, so the first is not a flip */
      static int told = 0;                                     /* 1 once the pot holds the position (cleared when the option is off) */
      const char *path = getenv("FEZ_SWITCH");
      if (path && SDL_TICKS_PASSED(SDL_GetTicks(), next)) {
        next = SDL_GetTicks() + 200;                           /* five reads a second is quick enough for a hand */
        int on = read_switch(path);
        if (on >= 0) {
          int flipped = was >= 0 && on != was;
          if (!desk.setup.switch_p3) told = 0;
          else if (flipped || !told) {
            /* The position goes into pot MP4 (full: down, 0: up), which blocks and the matrix can read. A flip also fires
               P3 on the next tick, as the word TRIG does. Both under one lock, so a block on P3 sees the new position.
               The first reading, or ticking the option, sets the pot without firing. */
            SDL_LockAudioDevice(dev);
            fez_set_pot(desk.synth, SWITCH_POT, on ? 32767 : 0);
            if (flipped) fez_pulse(desk.synth, 3);
            SDL_UnlockAudioDevice(dev);
            told = 1;
          }
          was = on;
        }
      }
    }
    if (desk.rec_toggle) { desk.rec_toggle = 0; if (desk.recording) rec_stop(); else rec_start(); }
    if (desk.recording) {
      if (rec_drain() != 0) rec_stop();                       /* the disk failed: stop rather than keep losing audio */
      else desk.rec_secs = (double)wav.frames / FEZ_SAMPLE_RATE;
    }

    Uint32 now = SDL_GetTicks();
    if (now - last_frame < 16) continue;

    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    /* The iPad's screen has rounded corners that hide what is drawn in them (the first letters of the tab bar). SDL2 cannot
       tell us how much they cover, so the desktop picture is drawn INSET points in from every edge, on black. */
    w -= 2 * INSET; h -= 2 * INSET;
    if (brick_mode) {                                        /* the handheld: a picture sized for the screen's real pixels, which SDL scales up */
      int ow, oh, k;
      SDL_GetRendererOutputSize(ren, &ow, &oh);
      desk_hand_size(ow, oh, &w, &h, &k);
      if (w != pw || h != ph) SDL_RenderSetLogicalSize(ren, w, h);
    }
    if (w != pw || h != ph) {                                /* new window size: new picture, new texture */
      free(pixels); if (tex) SDL_DestroyTexture(tex);
      pw = w; ph = h;
      pixels = malloc((size_t)pw * (size_t)ph * sizeof *pixels);
      tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, pw, ph);
      if (!pixels || !tex) { fprintf(stderr, "out of memory for a %dx%d picture\n", pw, ph); break; }
      desk_set_canvas(&desk, pixels, pw, ph);
    }
    /* 1) Under the lock: only what changes the synth (the UI's per-frame tick: key repeats, the handheld's sticks). While the
       lock is held the audio callback has to wait, so the meter's worst-case marker adds the longest recent lock to the
       callback's own worst time, both as a share of how long one buffer lasts. */
    SDL_LockAudioDevice(dev);
    Uint64 lock_t0 = SDL_GetPerformanceCounter();            /* timed from when we HOLD the lock: waiting to get it delays us, not the audio */
    desk.peak = out_peak; desk.cpu = cpu_avg; desk.cpu_peak = cpu_peak + lock_peak / buffer_secs; desk.clip = clip_left > 0;
    desk_tick(&desk, (double)(now - last_frame));
    if (brick_mode) pad_tick(&pad);
    /* OSC output: copy out what blocks wrote to OSC0..OSC15 since the last frame. It shares this lock rather than taking
       one of its own, which could mean waiting for the audio callback a second time every frame. */
    static struct { int n, value; } osc_msg[OSC_QUEUE];
    int osc_count = 0;
    while (osc_count < OSC_QUEUE && fez_osc_pop(desk.synth, &osc_msg[osc_count].n, &osc_msg[osc_count].value)) osc_count++;
    Uint64 lock_t1 = SDL_GetPerformanceCounter();            /* the lock's time ends here: the sending below is not part of it */
    SDL_UnlockAudioDevice(dev);
    /* ... and send it without the lock. ponytail: up to 16 ms late, as MIDI in; a sending thread if timing matters */
    for (int i = 0; i < osc_count; i++) { unsigned char b[OSC_MSG]; osc_out_send(b, desk_osc_encode(b, osc_msg[i].n, osc_msg[i].value)); }
    /* 2) Without the lock: the drawing. It takes a millisecond or two here and much longer on a small ARM board, and with the
       lock held the sound had to wait for it. The screens only READ the synth (nothing in desk_draw or pad_draw writes to
       it), so the worst a race can do is show a value the audio thread is halfway through changing: one frame of the
       picture a moment out of date. It cannot read out of bounds: every array is a fixed size, and the indices the screens
       use are clamped where they are used. (Strictly, C calls an unlocked read during a write undefined; in practice, for
       ints, floats and doubles on the machines FEZ runs on, it is a stale or fresh value. The scope has always worked so.) */
    Uint64 draw_t0 = SDL_GetPerformanceCounter();
    gfx_mono = desk.setup.mono;                              /* the saved screen choice drives the drawing */
    desk_draw(&desk);
    if (brick_mode) pad_draw(&pad);
    else pad_desk_draw(&pad);
    gfx_mono_pass(&desk.cv);
    double draw_secs = (double)(SDL_GetPerformanceCounter() - draw_t0) / (double)SDL_GetPerformanceFrequency();
    {                                                        /* the lock just held, kept as the worst for CPU_PEAK_HOLD seconds */
      double held = (double)(lock_t1 - lock_t0) / (double)SDL_GetPerformanceFrequency();
      lock_left -= (now - last_frame) / 1000.0;
      if (held >= lock_peak || lock_left <= 0) { lock_peak = held; lock_left = CPU_PEAK_HOLD; }
      static Uint32 last_log;                                 /* FEZ_LOAD_LOG=1: once a second, the two parts of the white marker */
      if (getenv("FEZ_LOAD_LOG") && now - last_log >= 1000) {
        last_log = now;
        fprintf(stderr, "load: audio avg %.1f%% worst %.1f%% | lock %.2f ms (worst %.2f ms) = %.1f%% of a %.1f ms buffer | drawing %.2f ms (unlocked)\n",
                cpu_avg * 100, cpu_peak * 100, held * 1000, lock_peak * 1000, lock_peak / buffer_secs * 100, buffer_secs * 1000, draw_secs * 1000);
      }
    }
    last_frame = now;
    SDL_UpdateTexture(tex, NULL, pixels, pw * (int)sizeof *pixels);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);               /* the clear is black (the trails leave their own colour set) */
    SDL_RenderClear(ren);
    SDL_Rect dst = { INSET, INSET, pw, ph };                 /* (brick mode: INSET is 0 there, and the logical size does the placing) */
    SDL_RenderCopy(ren, tex, NULL, brick_mode ? NULL : &dst);
    if (brick_mode) trail_draw(ren, pw, ph, now);            /* touch positions cover the whole screen: the logical picture there */
    else { int ww, wh; SDL_GetWindowSize(win, &ww, &wh); trail_draw(ren, ww, wh, now); }   /* and the whole window here, inset included */
    SDL_RenderPresent(ren);
    if (desk.bench_req == 1) desk.bench_req = 2;             /* the message is on screen now: run the test on the next pass */
  }

  if (desk.recording) rec_stop();                             /* close the file properly so its header is right */
  midi_close();
  osc_close();
  SDL_CloseAudioDevice(dev);
  free(pixels); if (tex) SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren); SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
