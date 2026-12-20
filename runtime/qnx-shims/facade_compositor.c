/*
 * A7 compositor: put the facade's drawn frame on the Q20 panel as root.
 *
 * The drawing half of A7 runs in dalvikvm as devuser and writes its RGBA8888
 * frame to a file (graphics_facade.cc, Q20_DRAW_RAW). dalvikvm cannot run as
 * root: pathtrust denies exec of untrusted-inode binaries even for uid 0
 * (token-wall section 27), and the ART runtime lives on untrusted UFS inodes.
 * So the frame producer (devuser) and the window owner (root) are split: this
 * is the root half. It is a single self-contained ELF, deployed through the
 * one writable trusted inode (/var/exfat/fs-exfat.so), which is the only way
 * to exec our own code as root.
 *
 * It runs the exact sequence navigator_probe.c proved composites as root
 * (token-wall section 27: context, window, group, display attach, 720x720
 * buffer, fill, post -> visible), but fills from the frame file instead of a
 * flat magenta, so the panel shows the real Prober decor.
 *
 * Build (match navigator_probe.c; link the device's own libscreen):
 *   arm-blackberry-qnx8eabi-gcc -O2 -o facade_compositor facade_compositor.c \
 *       -Wl,-rpath-link,<sysroot>/base/usr/lib \
 *       -L<device-libs> -lscreen
 *
 * Usage on device (as root, via the port-2225 sshd):
 *   facade_compositor <frame.rgba> [size]
 *       <frame.rgba>  tightly packed size*size*4 RGBA8888 (Q20_DRAW_RAW output)
 *       [size]        frame edge in px, default 720 (the square Q20 panel)
 * Env knobs:
 *   FACADE_WM=1       request a WINDOW_MANAGER context instead of APPLICATION
 *                     (fallback if an own-group APPLICATION window is not drawn)
 *   FACADE_ZORDER=n   window z order, default 200 (Navigator publishes 100)
 *   NAV_HOLD=n        seconds to hold the frame on screen, default 60
 *   FACADE_WATCH=1    A8 resident mode: never exit; poll <frame>.seq and
 *                     re-post the frame every time the seq content changes.
 *                     (The seq file, not mtime: QNX stat granularity is too
 *                     coarse for 30Hz, and the tmp+rename writer side makes
 *                     every update atomic. See graphics_facade.cc.)
 *
 * ponytail: the A8 transport is deliberately the tmp+rename file pair, not
 * the shared-memory framebuffer + semaphore from the original plan - the
 * frame file lives on RAM-backed /tmp and a 33ms poll is free. Upgrade to
 * shm when input latency or a resident app loop actually demands it.
 */
#include <screen/screen.h>
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

#define P(...) do { printf(__VA_ARGS__); fflush(stdout); } while (0)

/* Perf: realtime ms, the app's Java uptimeMillis base (1.79e12), so these
 * lines line up with the app's touch and Q20_SHM post lines. No input to post
 * delta here: the compositor cannot tell which frame answers a touch (the old
 * in2post was time since the last touch, so it climbed toward 1 s through
 * every press animation). Pair a touch with the first app post whose rows
 * change instead (NOD-29). */
static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
/* Screen event stamps are CLOCK_MONOTONIC ns (ages read a sane ~26 ms on
 * 12-19); against now_ms the age printed the boot epoch instead. */
static double mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
static double read_ms, swz_ms, post_ms;

static int envInt(const char* name, int fallback) {
  const char* v = getenv(name);
  return (v != NULL && v[0] != '\0') ? atoi(v) : fallback;
}

static const char* envStr(const char* name, const char* fallback) {
  const char* v = getenv(name);
  return (v != NULL && v[0] != '\0') ? v : fallback;
}

/* ---- A8 input: Screen pointer events -> an atomic input file ----
 * The devuser app polls <frame>.input.seq and drains <frame>.input
 * (lines "D x y" / "U x y"). Bounded queue, rewritten per event. */
#define MAX_INPUT_EVENTS 32
typedef struct { char kind; int x; int y; } in_ev;  /* D down / M move / U up */
static in_ev evq[MAX_INPUT_EVENTS];
static int evn = 0;         /* events currently in the ring (<= MAX)        */
static long ev_base = 0;    /* absolute count that has slid out of the ring */
static long ev_total = 0;   /* absolute count ever enqueued = the seq value */

static void publish_input(const char* framepath) {
  /* The file holds the last <=32 events, each prefixed with its absolute
   * 1-based index; the seq is the running total (ev_total). The reader keeps a
   * cursor (last index consumed), so nothing is lost between its polls and
   * nothing is replayed. The old code overwrote a bare delta and reset per
   * publish: two seq bumps inside one 33ms poll dropped a quick tap's DOWN,
   * leaving an orphan UP (NOD-26). Direct write + seq-bump-after-close (C
   * rename() is unreliable here); the reader tolerates a torn last line because
   * the seq is written only after this file is closed. */
  char ipath[520];
  snprintf(ipath, sizeof(ipath), "%s.input", framepath);
  FILE* f = fopen(ipath, "w");
  if (f == NULL) { P("publish fopen %s failed errno=%d\n", ipath, errno); return; }
  for (int i = 0; i < evn; i++)
    fprintf(f, "%ld %c %d %d\n", ev_base + i + 1, evq[i].kind, evq[i].x, evq[i].y);
  fclose(f);
  P("publish %d events (total %ld) to %s\n", evn, ev_total, ipath);
  char sp[540];
  snprintf(sp, sizeof(sp), "%s.seq", ipath);
  FILE* s = fopen(sp, "w");
  if (s != NULL) { fprintf(s, "%ld\n", ev_total); fclose(s); }
}

/* Add one event to the ring: 'D'/'M'/'U' touches carry x,y; 'K' keys carry the
 * sym and the QNX key flags. ev_total is the running count the reader cursors
 * on, ev_base the count that has slid out of the 32-event window. */
static void enqueue(char kind, int a, int b) {
  if (evn < MAX_INPUT_EVENTS) {
    evq[evn].kind = kind; evq[evn].x = a; evq[evn].y = b;
    evn++;
  } else {
    memmove(evq, evq + 1, (MAX_INPUT_EVENTS - 1) * sizeof(in_ev));
    evq[MAX_INPUT_EVENTS - 1].kind = kind;
    evq[MAX_INPUT_EVENTS - 1].x = a;
    evq[MAX_INPUT_EVENTS - 1].y = b;
    ev_base++;
  }
  ev_total++;
}

static void pump_input(screen_context_t ctx, screen_event_t ev, const char* framepath) {
  /* Bounded drain: SCREEN_EVENT_IDLE (12) can arrive in a flood and must not
   * starve the frame poll (found the hard way: no redraw ever ran). */
  for (int budget = 16; budget > 0; budget--) {
    errno = 0;
    int r = screen_get_event(ctx, ev, 0);
    if (r != 0) {
      static int last_rc = 0;  /* log only on change: this polls at 30Hz */
      if (r != last_rc) { P("get_event rc=%d errno=%d\n", r, errno); last_rc = r; }
      break;
    }
    int type = -1;
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_TYPE, &type);
    if (type == SCREEN_EVENT_NONE || type == SCREEN_EVENT_IDLE) continue;  /* poll idle */
    /* BB10's screen service delivers touch as device-specific types:
     * 100 = touch down, 101 = touch move, 102 = touch up (never the public
     * SCREEN_EVENT_POINTER - found empirically on the Q20). */
    if (type == 100 || type == 101 || type == 102) {
      int buttons = 0, pos[2] = {0, 0};
      long long stamp = 0;
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_BUTTONS, &buttons);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_POSITION, pos);
      screen_get_event_property_llv(ev, SCREEN_PROPERTY_TIMESTAMP, &stamp);
      /* age: dequeue minus the Screen event stamp, both monotonic */
      P("input touch type=%d buttons=%d pos=%d,%d t=%.0f age=%.1fms\n", type, buttons,
        pos[0], pos[1], now_ms(), mono_ms() - stamp / 1e6);
      enqueue((type == 100) ? 'D' : (type == 101) ? 'M' : 'U', pos[0], pos[1]);
      publish_input(framepath);
    } else if (type == SCREEN_EVENT_KEYBOARD) {
      /* The Q20's physical keyboard. KEY_SYM is the unicode codepoint for a
       * printable key or a 0xf0xx KEYCODE for a special one; KEY_FLAGS carries
       * KEY_DOWN (0x1). The app maps sym->KeyEvent; forward both. Logged first
       * so the Back/trackpad syms can be read off a real device (NOD-33). */
      int sym = 0, flags = 0;
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_KEY_SYM, &sym);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_KEY_FLAGS, &flags);
      P("input key sym=0x%x flags=0x%x t=%.0f\n", sym, flags, now_ms());
      enqueue('K', sym, flags);
      publish_input(framepath);
    } else {
      /* NOD-33 debug: what the Q20 really sends. Dump the touch/keyboard
       * properties so the real event codes can be read off this device.
       * Type 15 = the optical trackpad (buttons=1 on click); its movement
       * delta may be SOURCE_POSITION or JOG_COUNT, not POSITION. */
      int b = 0, pos[2] = {0, 0}, src[2] = {0, 0}, jog = 0, iv = 0, wheel = 0, sym = 0, flags = 0;
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_BUTTONS, &b);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_POSITION, pos);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_SOURCE_POSITION, src);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_JOG_COUNT, &jog);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_INPUT_VALUE, &iv);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_MOUSE_WHEEL, &wheel);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_KEY_SYM, &sym);
      screen_get_event_property_iv(ev, SCREEN_PROPERTY_KEY_FLAGS, &flags);
      P("input other type=%d buttons=%d pos=%d,%d src=%d,%d jog=%d iv=%d wheel=%d sym=0x%x flags=0x%x\n",
        type, b, pos[0], pos[1], src[0], src[1], jog, iv, wheel, sym, flags);
    }
  }
}

/* (Re)load the frame file into the window buffer and post it. Reuses the
 * caller's scratch buffer and the already-mapped window buffer. */
static int show_frame(const char* path, int size, unsigned char* frame,
                      void* ptr, int stride, screen_buffer_t buf,
                      screen_window_t win, screen_context_t ctx) {
  const size_t rowBytes = (size_t)size * 4;
  const size_t want = rowBytes * (size_t)size;
  double t0 = now_ms();
  FILE* f = fopen(path, "rb");
  if (f == NULL) return -1;
  size_t got = fread(frame, 1, want, f);
  fclose(f);
  if (got != want) return -2;
  double t1 = now_ms();
  /* The panel consumes BGRA. Since NOD-30 the frame producer (Skia, with the
   * BGRA shift config in SkUserConfig) already writes BGRA, so this is a plain
   * row copy. Before Skia the producer wrote RGBA and this swapped R/B per
   * pixel; if a frame ever comes back hue-swapped, that config regressed. */
  for (int y = 0; y < size; y++) {
    memcpy((unsigned char*)ptr + (size_t)y * stride, frame + (size_t)y * rowBytes, rowBytes);
  }
  double t2 = now_ms();
  int rect[4] = {0, 0, size, size};
  int prc = screen_post_window(win, buf, 1, rect, 0);
  screen_flush_context(ctx, 0);
  read_ms = t1 - t0;
  swz_ms = t2 - t1;
  post_ms = now_ms() - t2;
  return prc;
}

int main(int argc, char** argv) {
  setbuf(stdout, NULL);
  if (argc < 2) {
    P("usage: %s <frame.rgba> [size]\n", argv[0]);
    return 64;
  }
  const char* path = argv[1];
  const int size = (argc > 2) ? atoi(argv[2]) : 720;
  if (size <= 0) { P("bad size %d\n", size); return 64; }

  /* Scratch buffer for frame loads (filled per show_frame call). */
  const size_t rowBytes = (size_t)size * 4;
  const size_t want = rowBytes * (size_t)size;
  unsigned char* frame = malloc(want);
  if (frame == NULL) { P("oom %zu\n", want); return 71; }

  const int ctx_type = envInt("FACADE_WM", 0)
      ? SCREEN_WINDOW_MANAGER_CONTEXT : SCREEN_APPLICATION_CONTEXT;
  screen_context_t ctx = 0;
  errno = 0;
  int crc = screen_create_context(&ctx, ctx_type);
  P("create_context type=%s rc=%d errno=%d (%s)\n",
    ctx_type == SCREEN_WINDOW_MANAGER_CONTEXT ? "WINDOW_MANAGER" : "APPLICATION",
    crc, errno, crc == 0 ? "ok" : strerror(errno));
  if (crc != 0) return 1;

  /* Claim the power-manager role (as root this context is granted): the
   * navigator holds it normally, and killing the navigator powers the panel
   * off (black screen). A WM that replaces the navigator must keep the
   * display powered itself. */
  screen_context_t pm = 0;
  int pmc = screen_create_context(&pm, SCREEN_POWER_MANAGER_CONTEXT);
  P("create_context POWER_MANAGER rc=%d errno=%d (%s)\n", pmc, errno,
    pmc == 0 ? "ok" : strerror(errno));

  screen_window_t win = 0;
  if (screen_create_window(&win, ctx) != 0) {
    P("create_window failed errno=%d (%s)\n", errno, strerror(errno));
    return 2;
  }
  P("window ok\n");

  errno = 0;
  const char* group = envStr("FACADE_GROUP", "q20-facade");
  P("CREATE group \"%s\" rc=%d errno=%d\n",
    group, screen_create_window_group(win, group), errno);

  int fmt = SCREEN_FORMAT_RGBA8888;
  screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &fmt);
  int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
  screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage);
  int zorder = envInt("FACADE_ZORDER", 200);
  screen_set_window_property_iv(win, SCREEN_PROPERTY_ZORDER, &zorder);
  int alpha = 255;
  screen_set_window_property_iv(win, SCREEN_PROPERTY_GLOBAL_ALPHA, &alpha);
  int pos[2] = {0, 0};
  screen_set_window_property_iv(win, SCREEN_PROPERTY_POSITION, pos);

  /* Attach to display 0 (navigator_probe does this explicitly). */
  {
    int nd = 0;
    screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &nd);
    if (nd > 0) {
      screen_display_t* disps = calloc(nd, sizeof(screen_display_t));
      screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS, (void**)disps);
      P("attach display rc=%d\n",
        screen_set_window_property_pv(win, SCREEN_PROPERTY_DISPLAY, (void**)&disps[0]));
      /* keep the panel powered via the power-manager context */
      if (pm != 0) {
        int mode = SCREEN_POWER_MODE_ON;
        int prc2 = screen_set_display_property_iv(disps[0], SCREEN_PROPERTY_POWER_MODE, &mode);
        P("set display POWER_MODE=ON rc=%d errno=%d\n", prc2, errno);
      }
      free(disps);
    }
  }

  int visible = 1;
  screen_set_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &visible);
  /* A8: take pointer input even without explicit focus (the kiosk owns the
   * panel after the navigator is retired). */
  {
    int sens = SCREEN_SENSITIVITY_ALWAYS;
    screen_set_window_property_iv(win, SCREEN_PROPERTY_SENSITIVITY, &sens);
  }

  /* Set size explicitly: an own-group window inherits the display size, but
   * navigator_probe sets it anyway and screen_window.cc omitting it is a
   * suspected contributor to 0x0 windows. Be explicit. */
  int wsize[2] = {size, size};
  screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, wsize);
  int ssize[2] = {size, size};
  screen_set_window_property_iv(win, SCREEN_PROPERTY_SOURCE_SIZE, ssize);
  screen_set_window_property_cv(win, SCREEN_PROPERTY_ID_STRING,
                                strlen(group) + 1, group);

  if (screen_create_window_buffers(win, 1) != 0) {
    P("create_window_buffers failed errno=%d (%s)\n", errno, strerror(errno));
    return 3;
  }
  screen_buffer_t buf = 0;
  screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buf);
  void* ptr = NULL;
  int stride = 0;
  screen_get_buffer_property_pv(buf, SCREEN_PROPERTY_POINTER, &ptr);
  screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_STRIDE, &stride);
  P("buf=%p ptr=%p stride=%d\n", (void*)buf, ptr, stride);
  if (ptr == NULL || stride <= 0) { P("no cpu buffer\n"); return 4; }

  /* Initial frame: same failure semantics as the one-shot A7 mode. */
  int src = 0;
  if (!envInt("FACADE_SHM", 0)) {
    /* the shm mode has no initial file frame; the first sem_wait brings it */
    src = show_frame(path, size, frame, ptr, stride, buf, win, ctx);
    if (src == -1) { P("open %s failed errno=%d (%s)\n", path, errno, strerror(errno)); return 66; }
    if (src == -2) { P("short read on %s\n", path); return 65; }
    P("initial frame posted rc=%d\n", src);
  }

  if (envInt("FACADE_SHM", 0)) {
    /* NOD-29: shm + semaphore transport. The app memcpy's the packed frame
     * into the shm and posts the semaphore; the compositor waits instead of
     * polling the seq file. Input stays file-based (the app's 16ms poll). */
    const char* shmname = envStr("FACADE_SHM_NAME", "/q20frame");
    const size_t shmsz = (size_t)size * size * 4;
    int shfd = shm_open(shmname, O_CREAT | O_RDWR, 0666);
    if (shfd < 0 || ftruncate(shfd, shmsz) != 0) {
      P("shm_open %s failed errno=%d (%s)\n", shmname, errno, strerror(errno));
      return 67;
    }
    fchmod(shfd, 0666);  /* the umask leaves 0640 and the devuser app cannot open it */
    unsigned char* shm = (unsigned char*)mmap(NULL, shmsz, PROT_READ, MAP_SHARED, shfd, 0);
    sem_t* rdy = sem_open("/q20frame_rdy", O_CREAT, 0666, 0);
    chmod("/dev/sem/q20frame_rdy", 0666);  /* same for the named semaphore */
    if (shm == MAP_FAILED || rdy == SEM_FAILED) {
      P("shm mmap/sem failed errno=%d (%s)\n", errno, strerror(errno));
      return 68;
    }
    P("shm watch %s (semaphore), slay to stop\n", shmname);
    screen_event_t ev = 0;
    screen_create_event(&ev);
    for (;;) {
      if (ev != 0) pump_input(ctx, ev, path);
      /* sem_trywait + sleep, not sem_timedwait: the QNX timedwait's clock
       * base is ambiguous and the waits never woke (NOD-29). The trywait
       * keeps the input pump running while the app is idle. */
      if (sem_trywait(rdy) != 0) { usleep(10000); continue; }
      const double t0 = now_ms();
      for (int y = 0; y < size; y++)
        memcpy((unsigned char*)ptr + (size_t)y * stride, shm + (size_t)y * shmsz / size, (size_t)size * 4);
      int rect[4] = {0, 0, size, size};
      int prc = screen_post_window(win, buf, 1, rect, 0);
      screen_flush_context(ctx, 0);
      P("shm redraw rc=%d t=%.0f post=%.1f ms\n", prc, now_ms(), now_ms() - t0);
    }
  }

  if (envInt("FACADE_WATCH", 0)) {
    /* A8 resident mode: poll <path>.seq (content, not mtime) and re-post on
     * every change. Never exits; slay to stop. Also drains Screen pointer
     * events into <path>.input (polled by the devuser app). */
    screen_event_t ev = 0;
    screen_create_event(&ev);
    char seqpath[520];
    snprintf(seqpath, sizeof(seqpath), "%s.seq", path);
    char last[64] = {0};
    P("watching %s (33ms poll), slay to stop\n", seqpath);
    for (;;) {
      if (ev != 0) pump_input(ctx, ev, path);
      char cur[64] = {0};
      FILE* sf = fopen(seqpath, "rb");
      if (sf != NULL) { (void)fread(cur, 1, sizeof(cur) - 1, sf); fclose(sf); }
      if (cur[0] != '\0' && strcmp(cur, last) != 0) {
        memcpy(last, cur, sizeof(last));
        int rc = show_frame(path, size, frame, ptr, stride, buf, win, ctx);
        P("redraw rc=%d seq=%.32s t=%.0f read=%.1f swz=%.1f post=%.1f ms\n", rc,
          cur, now_ms(), read_ms, swz_ms, post_ms);
      }
      /* ponytail: a 16 ms poll (NOD-29, was 33) wakes even when idle; a
       * shared header with a blocking wait (NOD-28 stage X) replaces it. */
      usleep(16000);
    }
  }

  const int hold = envInt("NAV_HOLD", 60);
  P("holding %ds, look at the phone for the Prober decor frame\n", hold);
  if (hold > 0) sleep(hold);
  return (src == 0) ? 0 : 5;
}
