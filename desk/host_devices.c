/* Device setup and input polling on the main thread. Device discovery and disk I/O run outside the audio lock. */
#include <SDL.h>
#include <stdio.h>
#include "host.h"
#include "midi.h"
#include "osc.h"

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

/* The F2 page asks for the device lists when it opens or the user refreshes it. */
static void setup_scan(Desk *d) {
  /* Called by a locked key handler. The next queued event needs the new list immediately. */
  audio_unlock();
  int n = SDL_GetNumAudioDevices(0);                                           /* 0: outputs (1 would be inputs) */
  d->n_audio = 0;
  for (int i = 0; i < n && d->n_audio < SETUP_DEVS; i++) {
    const char *name = SDL_GetAudioDeviceName(i, 0);
    if (name) snprintf(d->audio_names[d->n_audio++], SETUP_NAME, "%s", name);
  }
  d->n_midi = midi_list(d->midi_names, SETUP_DEVS);
  audio_lock();
}

/* Several different devices can change in one batch of events. Reopen each once, then save once. */
static unsigned pending;

void setup_apply(Desk *d, int what) {
  (void)d;
  pending |= 1u << what;
}

void host_setup_init(void) {
  if (home_fez[0]) snprintf(setup_path, sizeof setup_path, "%ssetup.txt", home_fez);
  desk.setup_apply = setup_apply;
  desk.setup_scan = setup_scan;
  setup_load();
}

static void apply_devices(void) {
  unsigned changes = pending;
  pending = 0;
  if (!changes) return;
  if (changes & (1u << SETUP_AUDIO)) {
    int r = open_audio(desk.setup.audio);
    if (r < 0) {
      fprintf(stderr, "audio: %s\n", SDL_GetError());
      desk_say(&desk, "CANNOT OPEN THAT OUTPUT");
    } else desk_say(&desk, r ? "THAT OUTPUT IS NOT THERE: USING THE DEFAULT" : "OUTPUT CHANGED");
  }
  if (changes & (1u << SETUP_MIDI)) {
    if (!desk.setup.midi[0]) { midi_close(); desk_say(&desk, "MIDI OFF"); }
    else desk_say(&desk, midi_open(desk.setup.midi) == 0 ? "LISTENING TO MIDI" : "CANNOT OPEN THAT MIDI INPUT");
  }
  if (changes & (1u << SETUP_OSC)) osc_start();
  setup_save();
}

void host_inputs_start(int handheld) {
  if (desk.setup.midi[0] && midi_open(desk.setup.midi) != 0)
    desk_say(&desk, handheld ? "THE SAVED MIDI INPUT IS NOT THERE" : "THE SAVED MIDI INPUT IS NOT THERE (F2 TO CHOOSE)");
  osc_start();
}

void host_inputs_close(void) {
  midi_close();
  osc_close();
  osc_out_close();
}

void host_inputs_poll(void) {
  apply_devices();
  /* One full MIDI ring per pass. A busy virtual input must leave time to drain recordings and draw. */
  unsigned char mb[512];
  for (int i = 0; i < 8; i++) {
    int n = midi_read(mb, sizeof mb);
    if (n <= 0) break;
    audio_lock();
    desk_midi_bytes(&desk, mb, n);
    audio_unlock();
  }
  unsigned char ob[1536];
  for (int i = 0; i < 256; i++) {
    int n = osc_read(ob, sizeof ob);
    if (n <= 0) break;
    audio_lock();
    desk_osc_packet(&desk, ob, n);
    audio_unlock();
  }
}
