# NOD-31 window mode + NOD-33 live keys proven (2026-12-19)

The first device session after the Nov 26 link outage. Root sshd (2225) was
alive the whole time; every facade run happened over the root shell as
devuser (`on -u devuser /bin/sh -c "..."` - the device has no `su`).

## NOD-31 W phase 1: the real ViewRootImpl path, confirmed on hardware

`facade window` (Prober 6/6, Calculator 2/2, aot and -Xint), with the frames
pulled back as PNGs and verified by pixel (Prober: Material dark `#303030`
bg + `#e6e6e6` button with white glyphs; Calculator: light theme with its
`#1de9b6` teal). Two bugs blocked the first device runs:

1. **`addToDisplay` must return `ADD_OKAY|ADD_FLAG_APP_VISIBLE|
   ADD_FLAG_IN_TOUCH_MODE` (3), not 0.** `ViewRootImpl.setView` reads the
   APP_VISIBLE bit into `mAppVisible` (ViewRootImpl.java:622), and
   `getHostVisibility()` reports GONE without it: the first traversal then
   measures and lays out, skips the draw (`newSurface`), and - because
   viewVisibility is GONE - never reschedules. Symptom: sized views, no
   frame, `mTraversalScheduled=false` after the pump. Diagnosed with a
   throwaway reflection probe in `attachReal` (roots/mTraversalScheduled/
   mFrameScheduled/mFirst + decor.isDirty()).
2. **`Activity.mDecor` is only set by `ActivityThread.handleResumeActivity`
   (line 3164), which the facade replaces** - `makeVisible()` calls
   `wm.addView(mDecor, ...)` and throws `IllegalArgumentException: view must
   not be null` on a null decor. `attachReal` now sets it via reflection
   first, exactly like stock.

The window-mode Surface gets a REAL Screen buffer on the WM context
(`CREATE window group "q20-facade"`), no heap fallback. Regression
`facade all` stayed green (props/res/looper/gfx/activity, both modes).

## NOD-33: the physical keyboard, live

Kiosk setup (same as A8): compositor swapped into the trusted carrier inode
`/apps/sys.android.gYABgKAOw1czN6neiAT72SGO.ns/native/scripts/ls-oom-adj.sh`
(original script backed up at `/accounts/devuser/ls-oom-adj.sh.orig`),
navigator retired (`slay -f`), then `FACADE_WM=1 FACADE_WATCH=1 <carrier>
/tmp/frame.rgba 720` as root - detached, both sides, or the sshd kills them
on disconnect.

Measured off the real device:

| Key | Sym | Flags | Mapping |
|---|---|---|---|
| Back | 0xf232 | 0xc1 down / 0xc0 up | now pops the stack (like Escape) |
| Menu | 0xf067 | 0xc1/0xc0 | standard KEYCODE_MENU, already mapped |
| letters | unicode | 0xe1/0xe0, shifted 0x2e1/0x2e0 | typed via the KCM path |

Full loop proven: real keys typed `hello hi hello` into a live NotePad note
(`facade: keys ... handled=true` per char) and Back saved it. The T5 exit
minus the trackpad.

**Trackpad**: event type **15** (not in the public screen.h enum;
INPUT_EVENT_* numbering), click = `buttons=1`, motion delta NOT exposed in
POSITION / SOURCE_POSITION / JOG_COUNT / INPUT_VALUE / MOUSE_WHEEL (all
zero). The optical trackpad's motion likely needs an INPUT_PROVIDER context
(root-only) or BB10's own input stack - the next probe.

## Device-access notes (new)

- The root sshd (2225) drops connections occasionally (transient timeout /
  remote close); retry, keep commands short. 2 `fs-exfat.so` processes =
  healthy.
- No `su` on the device: `on -u devuser /bin/sh -c "..."` from the root
  shell is the way to run harness commands as devuser.
- `/tmp` is a symlink to `/dev/shmem` (RAM-backed); devuser can write it.
  Root-created transport files must be `chmod 666` before a devuser app
  writes them (the live loop's first frames fail EACCES otherwise).
- No `head` and no `printf` on the device shell (known, bites again).
- Panel blank until the compositor restarts AFTER the navigator is retired:
  start order matters (navigator first, then compositor claims the power
  role).

## Left on device

- Kiosk: compositor resident (latest binary in the carrier), live NotePad
  loop running, a note with typed text saved. Clean reboot restores the BB
  UI; the carrier still holds the compositor (fine for the next session).
- `window.png` / `window-calc.png` in `docs/video/` (untracked) + a raw
  Prober frame - ready for the T3/T5 takes.
