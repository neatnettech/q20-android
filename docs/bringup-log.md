# On-device bring-up log

Record of the ART 6.0.1 on Q20 bring-up, in the order the problems were
found and fixed. All of this happened on a live Classic via dev-mode SSH.

## Fixes applied to reach "runtime initializes"

| Problem | Fix |
|---|---|
| QNX sysroot lacks bionic/glibc headers | `runtime/art-qnx/compat/` shims (valgrind.h, memcheck, stdatomic.h, sys/ucontext.h, sys/syscall.h, link.h, byteswap.h, sys/sendfile.h, sys/prctl.h, sys/xattr.h, linux/*, netpacket/packet.h, openssl/opensslv.h) |
| ART uses futexes | `ART_USE_FUTEXES=0` on QNX (pthread fallback), patch 0010 |
| Debug-only stream operators never defined in 6.0.1 | `src/debug_operators.cc` defines them all |
| zip_archive/backtrace/nativebridge/atrace deps | stubs in `src/` with `ponytail:` markers |
| ARM signal context layout | `compat/qnx_sigcontext.h` + patched fault_handler_arm.cc |
| QNX main thread stack query | GetThreadStack parses `/proc/self/mappings` `{stack}` pages |
| no ashmem | `ashmem_create_region` via unlinked temp file in /tmp |
| no dl_iterate_phdr in SDK | real implementation over `/proc/self/mappings` + phdrs read from mapped memory, page-aligned segments |
| QNX procfs pathnames go stale after rename | read ELF phdrs from memory, not fopen |
| no sendfile | copy loop in libjavacore |
| no sigaltstack | implicit SO checks disabled (patch 0010), interpreter fallback |
| getpwuid_r buffer sizing | sysconf returns -1 on QNX, clamp to 4096 (patch 0020) |

## Boot sequence milestones reached on-device

1. dalvikvm loads libart.so, parses options, opens boot classpath dex files
2. Imageless boot: GC heap created, class loading started, failed on
   FindClass during Runtime.<clinit> (needs the boot image)
3. Boot image path: hammerhead M4B30X `boot.art` + `boot.oat` extracted
   from the factory image (sparse image converted with a Python parser)
4. Boot image loads: sections dumped, oat dlopened at exactly the expected
   addresses, GC heap + all spaces initialized
5. libjavacore (OsConstants, File, FileDescriptor, System, Memory, Posix:
   148 natives) registers cleanly
6. First oat compiled code execution crashes: NULL jump, LR inside the oat
   code section

## The remaining wall

The factory boot.oat code section contains absolute pointers to the
hammerhead libart.so (quick entrypoints, resolution stubs). Under our
libart.so those addresses are unmapped, so the first managed call jumps to
NULL. A foreign boot image can never execute under a different libart.so.

Conclusion: build `art/compiler` + `art/dex2oat` for QNX and generate the
boot image from the extracted dex on-device, so image and libart addresses
match.

## Censored content

The device password and SSH keys used during bring-up live only in local
temporary files outside this repository. Nothing device-identifying is
committed.

## dex2oat on QNX (2026-09-23)

Built `dex2oat` (Quick backend only) and got it running on the Q20. The
first on-device compilation succeeded: `hello.dex` -> `hello.oat` (17.7KB),
proving the whole chain (runtime + driver + Quick ARM backend + oat writer)
works on QNX.

Fixes that fell out:

* `BacktraceMap` was a null stub; dex2oat needs it for `ContainedWithinExistingMap`.
  Real implementation now parses `/proc/self/mappings` (CSV, one line per
  page, header first), merging consecutive pages with the same protection
  and name. Linux `/proc/<pid>/maps` kept as fallback.
* ashmem shim moved from `/tmp` (RAM backed on QNX, 512MB regions fail) to
  `ANDROID_DATA/tmp` on flash.
* Heap caps: 256MB works, 512MB anonymous mmap fails on QNX.
* `--compiler-backend=Quick` is mandatory (6.0 dex2oat defaults to the
  optimizing backend, which is not built).
* `BacktraceMap` constructor/destructor/ParseLine live in the stub now.

## Boot image build from quickened factory dex

The dex extracted from the factory boot.oat is quickened (invoke/iget
`-quick` opcodes). AOSP never feeds quickened dex to dex2oat, so three
changes were needed (patch 0040):

1. Verifier: accept quick opcodes in AOT mode instead of failing with
   "opcode only expected at runtime" (the verifier has full quick opcode
   handling via GetQuickInvokedMethod / GetQuickFieldAccess).
2. `VerifiedMethod`: generate the dequicken map for AOT, not only JIT, and
   drop the UseJit DCHECK in GetDequickenIndex.
3. Boot classpath verification failures are warnings now, not fatal DCHECKs
   (AOSP builds boot images with release dex2oat; our debug DCHECKs fired
   on icu classes).

Also: `-DNDEBUG` for release semantics like AOSP's own boot image builds,
and `framework.dex:classes2.dex` renamed to `framework2.dex` because the
colon splits the boot classpath (multidex jar support still needs a real
zip archive).

State: boot image build (13 dex files, base 0x70000000) gets through
verification of core-libart and deep into framework/telephony classes. A
SIGSEGV appears during the parallel compile phase (after verifying
SIMRecords.handleMessage). `-j1` run started to separate a race from a
deterministic crash; device dropped off USB before the run finished.

## SIGSEGV in the boot image build (2026-09-25)

The boot image build (13 dex files, -j1, -Xmx256m) crashes with SIGSEGV
during framework compilation. The crash point drifts across methods
(SIMRecords.handleMessage, org.apache.http.util.VersionInfo.toString,
xalan classes), always in the same code.

### Crash signature

* `pc` = dex2oat + 0x8998e = `ObjectReference<false, Class>::UnCompress`
  reading `[r3]` with r3 = 0xc
* `lr` = dex2oat + 0x878a3 = `AsMirrorPtr` frame
* Call chain: `IsArrayClass` -> `GetComponentType` -> `AsMirrorPtr` ->
  `UnCompress` on a NULL Class pointer (component_type_ sits at offset 0xc)
* Stack scan shows MarkSweep GC frames below the crash (RunPhases,
  MarkingPhase, ScanObject, ProcessMarkStack): a GC runs mid-compile and
  marks an object whose class pointer is NULL
* r0-r3 = 0xc constant across every run; pc/lr offsets identical across
  runs and ASLR

### Instrumentation added (patch 0050)

* Fault handler now dumps registers, library mappings, a stack scan, and
  dladdr-resolved frames (runtime_qnx.cc)
* Null guards in `RegTypeCache::GetComponentType` and `ClassJoin`
  (FindArrayClass failure) with warning logs: never fired
* `ScanObjectVisit` LOG(FATAL) on null-class objects: never fired before
  the crash
* Per-method verifier LOG(INFO): crash follows verification, not a
  specific method
* DexToDex pass logging: the dex-to-dex quickening never runs, so the
  crash is not in that pass

### Current hypothesis

Heap corruption during GC marking: an array object on the GC heap has a
NULL class pointer. Suspects, in order:

1. The QNX ashmem shim (flash-file-backed region): GC main space uses it;
   QNX mmap semantics for unlinked files may differ (MAP_SHARED
   re-mapping, COW behavior)
2. The imageless boot build heap layout (no image space, malloc space +
   ashmem main space + non-moving space)
3. A class linker allocation path writing an object's class field
   without the write barrier during compilation

### Ideas to pursue next

* Enable QNX core dumps and inspect the heap with the toolchain gdb
* GC bisect: `-Xgc:noconcurrent`, smaller heaps, `-XX:HeapGrowthLimit`
* Test the ashmem shim with plain mmap instead of file-backed ashmem
* Check the CMS card table / remembered set against QNX mmap behavior

## GC crash: zeroed object at main space + 0xf90 (2026-09-26)

The first GC during the boot image build crashes marking an all-zero
object near the start of the main heap space. Every run, both RosAlloc and
dlmalloc allocators: object address = main_space_begin + 0xf90, content
`0 0 0 0 0 0 0 0` (never written), yet present on the allocation stack.

Findings:

* Fault handler secondary crashes (stack scan past guard pages) masked the
  real signature at first; the kernel report (Process ... terminated ...
  ip= ref=) is the authoritative one
* The zeroed object is reached from the allocation stack, not from a
  parent scan (MarkObject holder log never fires for it)
* Instrumenting allocations shifts the crash (order-dependent corruption)
* Skipping the post-initialize prune GC and System.gc gets further, but
  other GC triggers (heap pressure) still crash

Workarounds in the tree (patch 0050): prune GC and explicit GC skipped on
QNX, RosAlloc replaced by dlmalloc. The root cause is still open; prime
suspects are the per-thread allocation stack bookkeeping and the GC root
visiting of dex caches on QNX.

Next steps: trace the allocation stack source of the bogus entry, enable
QNX core dumps for gdb inspection, or bisect with the earliest possible GC.

## GC crash root cause: card table clearing (2026-09-28)

The zeroed object was not corruption, it was ART zeroing the heap on purpose.

`CardTable::ClearCardRange` has a `!kMadviseZeroes` branch that does
`memset(start, 0, end - start)`. `start` and `end` are heap addresses, not
card addresses, so the branch memsets the space it was asked to clear cards
for. `kMadviseZeroes` is false on every target that is not `__linux__`
(`art/runtime/mem_map.h`), so this branch is always taken on QNX and never on
Android or Linux, which is why upstream never noticed.

The single caller is `Heap::ProcessCards`, which passes `space->Begin(),
space->End()` for each alloc space without a mod union table, reached from
`MarkSweep::MarkingPhase` with `clear_soft_references` handling for any
non-sticky GC. So the first full or partial GC wiped the whole main space
before marking it, and marking then walked objects whose class pointer had
just been zeroed.

Every symptom follows: the object at a fixed offset from the space start, the
all-zero content, allocator independence (RosAlloc and dlmalloc both), the
crash moving when allocation was instrumented, and sticky GCs surviving.

Patch 0060 clears the cards covering the range instead. The workarounds from
the previous session are reverted: RosAlloc is the allocator again, and the
prune and explicit GCs run again (patches 0040 and 0050 no longer skip them).

`Hello.java` now builds its message on the heap through StringBuilder and
calls `System.gc()` before printing, so the printed line is itself the GC
regression check.

Status: built 2026-09-28, not yet run on the device. Dev mode SSH was closed
and the key push failed, so the fix is unverified on hardware.

## Second blocker for Hello: missing ICU and charset natives (2026-09-30)

Found by reading the startup path, not on the device. A working boot image
alone would not have printed anything.

`Runtime::Start` calls `InitNativeMethods`, which loads libjavacore and then
runs `WellKnownClasses::LateInit`. LateInit caches `Runtime.nativeLoad`, and
looking up a method runs the class initializer, so `Runtime.<clinit>` and then
`System.<clinit>` execute. `initUnchangeableSystemProperties` calls
`ICU.getIcuVersion`, `getUnicodeVersion` and `getCldrVersion`. Our libjavacore
registered 6 of 39 native modules and none of those three, so the call threw
`UnsatisfiedLinkError`, the method id came back null, and `CacheMethod` did
`LOG(FATAL)`.

Separately, `System.out.println` reaches `Charset.forName("UTF-8")` through
`String.getBytes()`, which calls `NativeConverter.charsetForName`.

dex2oat cannot pre-initialize `System` into the image: it never starts the
runtime, class initializers run inside a transaction that aborts on any native
not listed in `unstarted_runtime_list.h`, and without `--image-classes` no
initializer runs at compile time at all.

`runtime/art-qnx/src/icu_stubs.cc` registers four natives: three constant
version strings and a `charsetForName` that recognises only the charsets whose
encoder is an ART native inside `String.getBytes` (UTF-8, ISO-8859-1,
US-ASCII, UTF-16BE). No ICU library and no `icudt55l.dat` are needed. A decode
or any other charset still fails, which is correct until ICU 55 is cross
built.

## Device runner is versioned now

The on-device invocation used to live only in a shell script under `/tmp`. It
is `runtime/art-qnx/device/run_core.sh` now, with `core` (4 dex image),
`boot13` (full 13 dex image), `hello` (AOT then interpreter) and `all`
targets. `make -f art-qnx.mk stage` assembles the staging directory, including
the rename of `framework.dex:classes2.dex` to `framework2.dex`.

The makefile no longer swallows compile and link failures: a failing rule
fails the build, and `make -k` is the way to sweep for errors instead.

The build environment was also unreproducible: the compose file referenced an
image (`q20-aosp6:trusty`) that no longer exists locally and there was no
Dockerfile, while the PlayBook GCC 9.3 toolchain is a Linux x86-64 binary and
cannot run on the macOS host at all. There is a `Dockerfile` now (ubuntu 24.04
plus make, patch, python3 and the gcc runtime libraries), wired into
`docker-compose.yml`. Verified by rebuilding `libjavacore.so` with the new ICU
stubs inside the container, and by disassembling `ClearCardRange` in the staged
`libart.so`: it computes the card addresses and memsets the card range, so the
Sep 28 binaries do carry the fix.

## First full device session since the card table fix (2026-09-30)

### Device access, solved

Dev mode was on (port 4455 answering) but sshd was not listening, because the
SSH key install had never succeeded. Two failures and their causes:

* A 4096 bit key with a comment field is rejected: "Invalid contents after ssh
  key". The device parser stops after the base64 blob and treats the comment as
  junk.
* A 2048 bit key is rejected with "Provided ssh key is too small (4096 bit
  minimum)".

What works: RSA 4096, public key file reduced to exactly two fields
(`ssh-rsa <blob>`), no comment. `blackberry-connect` (Connect.jar, shipped in
the toolchain at `qnx650/x86_64-linux/lib/`) then installs it and must keep
running, because that process holds the authorized session that keeps sshd
listening.

The device's sshd is OpenSSH 6.2 on QNX and drops the connection during key
exchange with modern defaults. It needs legacy algorithms:

```
-o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa
-o KexAlgorithms=+diffie-hellman-group14-sha1 -c aes128-ctr -m hmac-sha1
```

Device identity: `QNX BLACKBERRY-F9D7 8.0.0 2018/02/21 MSM8960_V3.2.1.1_F_CLASSICROW_Rev:11 armle`.
Login is `devuser`, home `/accounts/devuser` on flash, 7.4 GB free, about
3.5 MB/s over the USB link.

Device shell quirks that broke scripts: `/bin/sh` is ksh, and `head`, `tr`,
`nohup`, `id` and `whoami` do not exist. `sed 20q` replaces `head -20`. Use a
held SSH connection instead of nohup. scp is unreliable against this sshd, so
`cat file | ssh 'cat > dest'` is the transfer method, and tar over ssh for
trees.

### Patch 0060 confirmed on hardware

The card table fix works. Two full mark sweep collections completed during the
core image build:

```
Explicit concurrent mark sweep GC freed 13932(1361KB) AllocSpace objects, 56% free, 3MB/7MB, paused 1.007ms
Explicit concurrent mark sweep GC freed 6442(1600KB) AllocSpace objects, 64% free, 2MB/6MB, paused 0
```

Before the fix the first GC always died marking a zeroed object. RosAlloc is
the allocator again, and the prune and explicit GCs are no longer skipped. The
heap stays small during a core image build: it peaked at 7 MB.

### New blocker: image writer finds an ArtField with no relocation entry

The build now reaches image writing and fails there. The visible symptom was a
SIGSEGV, but that was the logging code: `FixupPointerArray` takes its
`LOG(FATAL)` branch and builds the message with `PrettyField`, which goes
`ArtField::GetTypeDescriptor` to `GetDexFile` to
`GetDeclaringClass()->GetDexCache()->GetDexFile()`, and the dex cache is NULL.
Patch 0070 prints the raw pointers first, which produced the real diagnostic:

```
No relocation entry for ArtField @ 0x1153b438 idx=672/15799 dex_field_index=672
access_flags=0x1a declaring_class=0x16340470 dex_cache=0 array=0x10d91000
```

So a DexCache resolved fields array (15799 slots, so core-libart) still points
at an ArtField whose declaring class has no dex cache by the time the image is
written.

### Missing flag found: --image-classes

A boot image build needs `--image-classes`. Without it dex2oat creates an empty
image class set (`art/dex2oat/dex2oat.cc:1223`), so
`CompilerDriver::IsImageClass` answers false for every class and
`PruneNonImageClasses` strips all of them. AOSP always passes it:
`art/build/Android.oat.mk:111,229` use
`--image-classes=$(PRELOADED_CLASSES)` for both the host and target core
images. `frameworks/base/preloaded-classes` is in the tree (3832 entries) and
is now staged and passed.

Adding it changed GC behaviour (different numbers of objects freed) but the
image writer still fails the same way.

### What the evidence rules out

* Not a bound mismatch in the prune loop: `DexCache::NumResolvedFields()` is
  defined as `GetResolvedFields()->GetLength()`
  (`art/runtime/mirror/dex_cache.h:88`), the same length the image writer
  iterates, so slot 672 was covered by the pruning pass.
* Not specific to the concurrent collector: `-Xgc:nonconcurrent` produced an
  identical crash with identical numbers of freed objects, so the concurrent
  only paths (root checkpoints, the new roots log) are not the difference.

That leaves two live hypotheses, in order: the GC at
`art/compiler/image_writer.cc:101` frees a class that pruning decided to keep,
or the declaring class was never registered in the class table and is
legitimately garbage that pruning failed to notice.

### Diagnostics still masked

* The fault handler's conservative stack scan walks past the end of the mapped
  stack and faults, so the kernel report describes the handler's own second
  fault. The dladdr attribution in those reports is also misleading: it names
  the nearest exported symbol, `X86InstructionSetFeatures::FromBitmap`, for
  code that has nothing to do with x86. Resolving `mapaddr` or the printed pc
  against the binary with addr2line is the reliable method.
* No core file is produced despite "core dumped", and the toolchain ships no
  cross gdb, so addr2line over the fault handler's scan is currently the only
  backtrace method.

### 2026-10-01: root cause, fix, and first managed execution

The slot 672 dangling field was chased with three probes in one binary:
a write tracer in `ClassLinker::FindField`/`ResolveFieldJLS`/
`InitializeClass`, slot-672 read checkpoints around the prune and the GC, and
raw array reads at prune time. Findings:

* Slot 672 of core-libart's dex cache is written once, early (line 1505 in the
  log), by a FindField resolving `android.icu.impl.PluralRulesLoader.UNKNOWN_RANGE`.
* At prune time the slot is populated, but the prune loop saw it as empty:
  `DexCache::GetResolvedField()` returns nullptr for fields whose declaring
  class is erroneous, so `PruneNonImageClasses` never cleared the slot.
* Why is PluralRulesLoader erroneous? The factory boot dexes are quickened,
  and its `<clinit>` contains `invoke-virtual-quick`:
  `Verification error in void android.icu.impl.PluralRulesLoader.<clinit>()`
  ... `Cannot infer method from invoke-virtual-quick`. Two classes fail this
  way (PluralRulesLoader and android.icu.text.PluralRules), both soft failures
  in dex2oat.
* Prune then removes the erroneous class (not an image class), the explicit GC
  reclaims it, and FixupPointerArray dies on the dangling ArtField.

Fix in PruneNonImageClasses: read the raw array element
(`GetResolvedFields()->GetElementPtrSize`) instead of the filtered
`GetResolvedField`, so fields of erroneous classes are cleared like any other
non-image class. Patch 0070 now carries both the diagnostics and this fix.
M1 (core image) builds clean: core.art 3.0 MB, core.oat 23.5 MB, heap peaked
at 7 MB.

### M2: Hello World runs, both modes

* hello.oat compile needed image-only flags removed (`--image-classes`,
  `--base` are rejected for non-image builds) and `-Xnorelocate` (there is no
  patchoat on this port).
* AOT: prints `Hello from ART 6 on QNX! gc ok`, exit 0. Hello.main ran the
  Quick-compiled code from the dalvik-cache oat (no interpreter entry for it).
* -Xint: initially a deterministic SIGSEGV at the top of
  `ExecuteGotoImpl` (a store into its freshly allocated frame) right after
  printing, on the finalizer thread while it ran its exit bookkeeping
  (ThreadGroup.removeThread and the CollectionUtils chain), fully interpreted.

Two QNX stack bugs behind it:

1. `GetThreadStack` merged every thread's {stack} pages into one range, so
   every thread got the lowest thread's stack base. The interpreter overflow
   check (frame address < stack_end) could never fire for threads above the
   lowest one. Fixed by picking the {stack} run that contains a local
   variable's address (patch 0010, GetThreadStack section).
2. The interpreter is built -O0 in the bring-up build, giving ExecuteGotoImpl
   a ~17 KB frame per invocation. QNX grants threads far less stack than the
   requested 8 MB (attached threads observed at 128 KB). The interpreter files
   are now always built -O2 (art-qnx.mk), which AOSP also does.

With both fixes, the deep finalizer exit chain fits and both modes exit 0.
`sh run_core.sh all` is green end to end: core image, hello.oat, aot and int.

Known follow-ups, none blocking:

* Quickened opcodes fail verification in the port's verifier
  (invoke-virtual-quick), so android.icu plural classes are unusable at
  runtime until the verifier learns quickened opcodes or the dexes are
  unquickened. Patch 0040 covers the compiler side only.
* The runtime still attempts `execv` of dex2oat (fork fails on QNX with
  "Not enough memory") when an oat is missing; the precompiled-oat path
  avoids it.
* `Current thread not detached in Runtime shutdown` warning at exit, cosmetic.

### 2026-10-01: quickened verifier fix, all boot classes verify

Five boot classes failed verification in every build
(PluralRulesLoader, PluralRules, MeasureFormat, CurrencyFormat,
TimeUnitFormat), all for the same reason: the factory dexes are quickened,
and the verifier hit an invoke-virtual-quick whose receiver register type
has no class (provably null, in PluralRulesLoader.<clinit> at dex_pc 0xDD5:
`invoke-virtual-quick {v3}, vtable@16`). The original method index is
unrecoverable from a vtable index without a receiver class, but such an
invoke throws NPE at runtime and never returns, so the verifier now accepts
it conservatively (result register left unknown). The same treatment for
quickened field accesses with a classless object register: a quick get sets
the destination to Conflict.

Patch 0040 carries the change. Confirmed on hardware: boot13 builds with zero
verification failures, and at runtime PluralRules loads, verifies, and runs
its <clinit> under -Xint.

The next gap on the ICU path is unrelated to quickening: java.util.regex
needs its libjavacore natives (Pattern.compileImpl etc.), still deferred
with the other framework natives.


### 2026-10-01: A1 to A3, the Prober APK runs on device

The APK ladder (docs/apk-milestones.md) started. A1: the host build works
(aapt2 + javac + d8, all under gitignored toolchains/android-tools), producing
q20prober.apk with classes.dex, resources.arsc and a launchable Activity. The
app has a headless main() self test so early milestones run without a window.

A2: the zip_archive stubs are gone. Real libziparchive (system/core) plus
FileMap and libbase/file.cpp now compile into libart.so behind a small QNX
shim (posix_madvise instead of madvise, DEFFILEMODE, O_NOFOLLOW, string.h).
dex2oat reads classes.dex straight out of the APK on device.

A3: dalvikvm loads the APK from the zip, defines Q20Prober (superclass
android.app.Activity resolved from the full boot image), verifies and runs
main() headless, interpreted and AOT (compiled oat, zero runtime verification
of the app class). Both modes print the self test and exit 0.

One layout fix came out of it: the full boot image at --base=0x70000000
reserves heap through 0x784e5000, overlapping the loaded libraries
(libgcc_s at 0x7800c000). All images now build at --base=0x6f000000, which
keeps the reserved region (image + oat + non-moving space) below the
libraries. Everything was rebuilt at the new base and stays green.


### 2026-10-01: A4 Screen probe: windows yes, compositing no (bare process)

The probe (runtime/qnx-shims/screen_probe.c) links against the device's own
/base/usr/lib/libscreen.so (the 6.5 SDK lib statically linked speaks an
incompatible protocol and crashes on array properties; the SDK arrays are
caller-allocated, sized by SCREEN_PROPERTY_DISPLAY_COUNT).

Findings for an unsigned dev-mode SSH process:

* Context, window, window group, and window buffers all create successfully.
* The window buffer IS CPU-mappable: 720x720 RGBA8888, stride 2944, real
  pointer, filled and posted, post and flush return success.
* Display[0] is the INX 720x720 panel, attached and powered on.
* After post the window reports position=60,60 visible=1, zorder 0x7fffffff.
* Nothing ever renders to the phone screen.

So the Screen server accepts everything from an unprivileged process but the
compositor never draws its windows. The likely reason: BB10 composites only
windows of registered apps (launched through the app framework); a raw SSH
process is not an app. The A7 route therefore needs the app-launch path (the
BAR/app registration the factory Android runtime used), not a bare process.

Next probe for that: package the same drawing code as a dev-mode BAR app and
launch it through the launcher; if it renders, Android app processes get the
same treatment and A7 stays open for real.

### A4 follow-up: the app-launch path is blocked at the deploy tool

The SDK ships the full BB10 deploy toolchain (BarDeploy.jar, BarPackager.jar,
BarSigner.jar, DebugTokenRequest.jar), but BarDeploy 1.3.0 (PlayBook era)
rejects the 10.3.3 device at authentication with "peer not authenticated",
while the newer qconndoor protocol used by Connect.jar (which pushes SSH keys
successfully) has no install commands. Debug tokens are unobtainable (RIM
servers dead). Options for getting the app-launch context: a BB10 NDK
(host_10_3_1_12) blackberry-deploy from a mirror, or protocol RE of the
BarDeploy auth against 10.3.3. Both are a dedicated session; parked for now.

Notable for later: the drawing path itself is proven from a bare process
(CPU-mappable 720x720 window buffer, post succeeds), so once a window gets
composited via the app-launch route, pixels follow.

### 2026-10-01: both install paths dead: the debug token wall

Tried every device-side install route for the compositing test:

* BAR via Files app: "Unable to open" (no local .bar handler on 10.3.3).
* BAR via Browser download (correct vnd.rim.bar MIME, served over the USB
  link): downloads fine, no install prompt; 10.3.3 has no browser .bar
  install hook.
* BarDeploy 1.3.0 (PlayBook SDK): "peer not authenticated" against 10.3.3.
* APK via the factory Android runtime (shared storage = Android /sdcard,
  confirmed by browser downloads landing there): PackageInstaller runs, user
  enabled unknown sources and disabled verification, install fails with
  "unable to install this app" for BOTH our API 18 APK and the factory's own
  Calculator.apk.

Conclusion: BlackBerry's Android runtime refuses APKs that are not signed
with a device debug token. Debug tokens cannot be obtained any more (RIM
servers down; TokenLoader dead per the research repo). The same wall likely
blocks BAR installs. Combined with the earlier finding that bare processes
create windows but never composite, the A7 display route is blocked until
one of: a BB10 NDK deploy tool that authenticates to 10.3.3 AND a token
bypass, or the device root route from the research repo (btool autoloader
patch, real uid-0 root achieved on another Classic) to lift the policy.

The productive direction stays headless (A5+). The display work from here is
research, not plumbing: the factory runtime's window promotion mechanism
(uid 100181000 app uids, launcher-inherited session) is the reference for
what our processes must replicate once a bypass exists.

### 2026-10-01: A5 framework slice, 6 of 7 headless checks pass on device

The qconn transport (runtime/qnx-shims/qconn_exec.py, file push + shell exec
over port 8000) replaced SSH as the device harness. libjavacore grew the A5
native set: java.util.regex (ICU 46 static libs from the sysroot, with three
libcore patches: strenum.h instead of ustrenum.h, refreshInputText no-op
since the non-moving GC keeps UTexts valid, U_FORMAT_INEXACT_ERROR removed),
android.util.Log and android.os.SystemClock (framework JNI files plus a
libutils subset: String8, String16, Unicode, Timers, Static, SystemClock,
SharedBuffer), a liblog shim (logs to stderr and $ANDROID_DATA/qnx-android-log.txt),
an AndroidRuntime stub header, and QNX shims (endian.h, sys/system_properties.h).

On device, the Prober headless self test now reports:
PASS arithmetic, PASS regex matches, PASS regex replace, PASS SystemClock,
PASS Log, PASS ICU PluralRules (forLocale + select with real data), and
FAIL Bundle: BaseBundle needs Parcel, whose natives sit behind libbinder.
That is the binder milestone, recorded as the next gap.

### 2026-10-01: A5 complete, 7 of 7 headless checks pass on device

The final A5 gap closed: Bundle now works. libjavacore gained the real AOSP
userspace binder subset for local Parcel serialization:
frameworks/native/libs/binder (Parcel.cpp, TextOutput, BufferedTextOutput,
Debug, Static) plus android_os_Parcel JNI, libutils VectorImpl and RefBase,
and external/safe-iop. The actual binder IPC layer is stubbed
(src/binder_jni_stubs.cc: ProcessState, IPCThreadState, javaObjectForIBinder
and friends return NULL), which is enough because Bundle only uses Parcel as
a local buffer. The real driver client lands with the system-services stage,
backed by the resmgr binder driver in the research repo.

Port work behind it: bionic UAPI headers pulled in for linux/binder.h
(linux/types.h shim, __packed and __u types in art_qnx_compat.h, SIZE_T_MAX),
a gcc 9 Vector.h fix recorded as patch 0091, the Parcel local ref fix folded
into patch 0090, and -fpermissive for the javacore build.

On device, the full A5 board now reads: PASS arithmetic, regex matches,
regex replace, SystemClock, Log, ICU PluralRules, Bundle. The facade charter
in docs/apk-milestones.md governs from here: replace all BlackBerry legacy
with plain Android, no Google services.

### 2026-10-18: A6 phases 0 to 2: properties, resources and the Looper on device

A6 turned out larger than its row in docs/apk-milestones.md: measuring the
Prober layout headless already reaches graphics natives (RenderNode, Path,
Paint) and three binder services (window, display, activity). The plan splits
it into phases, each with a launcher mode as its runnable check:
`sh run_core.sh facade [props|res|looper|gfx|activity|all]` runs our own
launcher (apps/q20facade, the seed of an ActivityThread replacement) against
the unmodified Prober APK, AOT and `-Xint`.

Phase 0, binder at r81: frameworks/native (include and libs/binder) was an r1
copy missing the 2016 Parcel fixes; every other tree is android-6.0.1_r81.
Refetched (the tree is gitignored, so the commands live here):

```
cd frameworks/native && mv include include.r1 && mv libs/binder libs/binder.r1
mkdir -p include libs/binder
B=https://android.googlesource.com/platform/frameworks/native/+archive/refs/tags/android-6.0.1_r81
curl -sfL $B/include.tar.gz | tar xz -C include
curl -sfL $B/libs/binder.tar.gz | tar xz -C libs/binder
rm -rf runtime/art-qnx/build/javacore
```

libjavacore now links against libart with `--no-undefined`, so a symbol that
used to fail only on the phone fails the build. The r81 Parcel added none.

Phase 1a, properties and ICU: no property service on QNX, so property_get and
property_set (src/android_os_qnx.cc) read `$ANDROID_ROOT/build.prop`
(device/build.prop). Three keys are mandatory: `ro.build.version.sdk=23`
(SDK_INT 0 rejects every `-vNN` resource), `ro.build.version.all_codenames`
and `ro.product.cpu.abilist32` (Build.<clinit> indexes element 0 of both).
The real libcore ICU natives replace the version stubs, on the sysroot ICU 4.6
(patch 0100): static data instead of a mapped icudt55l.dat, guards for
ucurr_getNumericCode, ucurr_isAvailable and UStringEnumeration, NumberFormat's
old EStyles enum (UNUM_CURRENCY silently meant kPercentStyle), the titlecase
flags from ucasemap.h, and English fallbacks because the 4.6 data has no
AmPmMarkersNarrow, which had made initLocaleDataNative fail for every locale.
java_lang_Character.cpp compiles unchanged. One ScopedLocalFrame in JNI_OnLoad
keeps the main thread's local reference table clean for all stock register
functions.

Phase 1b, resources: real libandroidfw (9 files, -O2) plus the AssetManager,
StringBlock and XmlBlock JNI. Patch 0101 compiles out verifySystemIdmaps
(fork, capset and exec of an idmap binary the phone does not have).
Resources.getSystem() then reached StandardCharsets.<clinit>, which needs
Charset objects for UTF-16 and UTF-16LE: the charset stub now recognizes both
names (converting with them still fails loudly). framework-res.apk is staged
under `$ANDROID_ROOT/framework`. Resources.getSystem() takes 52 ms AOT and
63 ms interpreted.

Phase 2, the message pump: libutils Looper on a pipe and poll (patch 0102)
under the stock MessageQueue JNI, plus Binder Java statics (calling identity
is always this process, clearCallingIdentity deterministic for Looper.loop's
check) and Trace's enabled tags query. A post from a second thread while the
pump sleeps toward a 300 ms message runs at 143 to 155 ms, so the pipe wake
works; a broken wake would show about 300.

On device, both modes: prober 7/7, props 3/3, res 4/4, looper 6/6.
`/system/etc/fonts.xml` is not readable for devuser, so Typeface.<clinit>
takes its missing file path, as the facade plan assumes.

### 2026-10-18: A6 complete: the Prober Activity runs and lays out headless

Phase 3a, graphics facade (src/graphics_facade.cc): the Paint, Path, Matrix,
RenderNode, ColorFilter and EmojiFactory natives a View tree reaches while it
is built, measured and laid out. No Skia: Paint keeps plain state and measures
with the sysroot FreeType 2.4.9 on Roboto-Regular.ttf (unscaled advances times
size over units per em; ascent, descent, top and bottom from the face with
Skia's signs and rounding). Path keeps points so PathInterpolator can
approximate its curve; Matrix is real 3x3 math for the registered operations;
RenderNode is a property bag. The stock PropertyValuesHolder JNI compiles
unchanged. `-Xint` also needed the libcore Float and Double natives, which
AOT code inlines as intrinsics. On device at 48 px: H advances 35.0 px,
ascent 45 above the baseline, descent 12 below, "count: 0" is 173 px wide,
fast out slow in at 0.5 gives 0.775.

Phase 3b, the Activity: the launcher prepares the main Looper, installs the
fake services, parses the manifest with the real PackageParser, builds an
ActivityThread, a LoadedApk (includeCode false, so the app comes from the
launch classpath), the real ContextImpl app and activity contexts and an
Application, then creates the Activity through the public
Instrumentation.newActivity (which calls attach) and drives
callActivityOnCreate, performStart, callActivityOnPostCreate and
performResume. Theme.Material.NoActionBar stands in for DeviceDefault, whose
action bar needs a PackageManager and bitmap decoding.

Phase 4, measure and layout: the decor is measured EXACTLY 720x720 and laid
out; no ViewRootImpl, AttachInfo or Choreographer is needed. Same tree, AOT
and `-Xint`:

```
facade: view DecorView 0,0 720x720
facade: view   LinearLayout 0,0 720x720
facade: view     ViewStub id=action_mode_bar_stub 0,0 0x0 gone
facade: view     FrameLayout id=content 0,0 720x720
facade: view       LinearLayout 0,0 720x720
facade: view         TextView id=counter_text 273,279 173x65 "count: 0"
facade: view         Button id=bump_button 272,344 176x96 "bump"
facade: activity passed=6/6
```

The service surface, logged by the fakes, is the research result: display
getDisplayInfo and registerCallback, activity setTaskDescription,
checkPermission and getActivityOptions (twice), window
getCurrentAnimatorScale and hasNavigationBar. accessibility is looked up 14
times and tolerated as missing. Everything else in the Activity path stays in
process.

The only native added on the way that the plan had not traced was Matrix
(View, VectorDrawable and RippleDrawable create Matrix fields). One open
diagnostic issue: Java stack traces printed on device contain only app and
launcher frames, never framework (boot image) frames, in both modes; the
UnsatisfiedLinkError text named the missing native each time, so it did not
block A6.

Full suite on device, AOT and `-Xint`: prober 7/7, props 3/3, res 4/4, looper
6/6, gfx 5/5, activity 6/6.

### 2026-10-20: A7 phase 1: the software rasterizer, host-verified

A6 measures and lays out the View tree but draws nothing. A7's first step is a
drawing engine that turns the laid-out tree into pixels in an RGBA8888 surface
— the exact format of the CPU-mappable window buffer A4 proved posts to the
panel (R,G,B,A bytes, stride 2944 for 720 wide).

`runtime/art-qnx/src/raster.{h,cc}` is that engine: a software canvas with a
save/restore stack (translate + rect clip), src-over blending, solid fills, and
FreeType glyph runs measured and rendered from the same face the A6 metrics
path uses. No Skia, no JNI, no ART — portable C++ + FreeType, so it compiles
into the device facade beside graphics_facade.cc AND builds on the host, where
`raster_test.cc` renders the Prober's A6 layout (DecorView 720x720, counter
TextView at 273,279 173x65 "count: 0" at 48px, bump Button at 272,344 176x96)
and asserts the pixels. It also carries a dependency-free PNG writer (stored
DEFLATE, no zlib) to eyeball the output; PIL decodes it clean.

`make -f runtime/art-qnx/src/raster.mk test` builds and runs host-side: 11/11
assertions pass (blend to mid-gray, clip containment, padded-stride equality,
the three layout fills at exact colors, >150 glyph pixels inside the counter
box, none above it). The rendered PNG shows the layout correctly; the host
font (DejaVu) is wider than Roboto so "count: 0" overflows the Roboto-measured
173px box and the clipRect cuts the "0" — correct behavior, and it fits on
device with Roboto.

Deliberately NOT done here: the android.graphics.Canvas JNI that forwards onto
this engine, and any change to art-qnx.mk. That binding is mechanical (each
Canvas native is a one-line forward, mapped at the foot of raster.h) but
untestable without the device, so per the project rule it waits for the
on-device A7 session, which wraps a posted window buffer in a Surface, runs one
decor.draw(canvas) pass, and posts.

### 2026-10-20: A7 phase 2: the Prober's View tree rasterized on the phone

The drawing half of A7 is done and confirmed on hardware. The compositor half
is not, and the two are now cleanly separable.

**What runs.** `sh run_core.sh facade draw` takes the laid out tree from A6,
locks a Surface, draws it, and posts. 8/8 checks pass in AOT and in `-Xint`.
The frame it produces is the Prober's own window: the Material dark background
at `#ff303030`, "count: 0" in Roboto at its laid out position in 70 percent
white, and the Button's Material shape inset by 4dp horizontal and 6dp
vertical inside its 176x96 bounds, exactly as the theme specifies.

**How it is wired.** 35 Canvas natives and 4 Surface natives live in
`graphics_facade.cc`, the same translation unit as the FreeType face and the
Paint state they read, which is why no accessor header was needed.
`android.view.Surface` is the registration host because `JNI_OnLoad` can only
`FindClass` boot classpath types, so a facade owned native class would never
resolve; Surface already declares `nativeLockCanvas` and
`nativeUnlockCanvasAndPost`, which is precisely this contract. The launcher
constructs a Surface through its reflection door (the no argument constructor
is hidden from `android-23.jar`), forces `mNativeObject` non zero, locks,
calls `decor.draw(canvas)`, and posts.

Every native signature was read out of
`frameworks/base/graphics/java/android/graphics/Canvas.java` rather than
recalled, and **nothing was missing on the first device run**: no
UnsatisfiedLinkError, in either mode.

**One real portability bug.** The device build is `gnu++11`, where a struct
with default member initializers is not an aggregate, so `raster::Rect{a,b,c,d}`
and `raster::Surface{...}` compiled on the host (c++14) and failed on the
target. Both now have explicit constructors. Host test: 20/20.

**The buffer refusal, and that it is intermittent.** The first device run got
`screen_create_window_buffers: Operation not permitted` and fell back to a
heap surface; the next two runs allocated a real window buffer (720x720,
stride 2944) and posted with rc=0. Same binary, same user, no state change we
made. Treat it as a flaky allocation rather than a privilege wall until it is
reproduced; `screen_get_window_property_iv(BUFFER_SIZE)` returns rc=-1 before
allocation, so it tells us nothing in advance, and `SCREEN_PROPERTY_POWER_MODE`
reads back junk (30336) with rc=0 on this build, so the power poke is now
conditional and effectively pointless.

Because the fallback exists, a missing window costs the panel and not the
proof: `Q20_DRAW_PNG=<path>` writes the frame through the engine's own PNG
writer either way, and that file is how both frames above were read back.

**Two defects the frame shows, both outside the drawing path.**
`Q20_DRAW_TRACE=1` logs every draw call with its colour and geometry:

```text
drawRect 0,0 720x720 #ff303030 style=0
drawRun 8 glyphs at 0,51 #b3ffffff size=48.0 first=U+0063
drawRoundRect 8,12 160x72 #ffffffff
drawRun 4 glyphs at 25,30 #ffffffff size=28.0 first=U+0042
```

The label is drawn (4 glyphs, starting 'B', so `textAllCaps` works), and the
text colours are the correct Material dark values. The button fill arrives as
pure white, which no Material palette contains, and the white label then
vanishes into it. The theme attributes themselves resolve correctly:
`colorButtonNormal` comes back `type=3` (string) pointing at framework
resource `0x10600f4`, which is what a colour state list XML looks like. So the
loss is downstream, in loading that colour state list, and it belongs to the
resources work, not to A7. Next probe: walk `bump.getBackground()` and print
the GradientDrawable's resolved `mSolidColors`.

**Compositing is still unanswered**, for a mundane reason: the phone was
password locked for this whole session, so nothing composites regardless and
there was no foreground app to borrow a window group from. See
docs/token-wall-and-device-access.md section 11 for the privilege sweep
(devuser gets APPLICATION, is refused WINDOW_MANAGER, DISPLAY_MANAGER and
INPUT_PROVIDER) and for the one experiment left to run.

## A9: NativeConverter and StaticLayout natives (2026-11-06)

The two native families A8 hit, and every real app needs, are in
`libjavacore.so` and proven on the Classic.

Charsets: `src/icu_stubs.cc` is gone. The stock
`libcore_icu_NativeConverter.cpp` now runs on the sysroot ICU 4.6, whose static
data already carries the converter tables (windows-1250 is `ibm-5346`) and the
alias table. Its one construct newer than 4.6, `icu::UStringEnumeration`, is
swapped for the C enumeration by patch 0103. Proof: the Prober's new charset
decode check passes (a `Reader` over UTF-8, plus a windows-1250 byte), and with
the A8 library swapped back it fails with `UnsatisfiedLinkError` on
`NativeConverter.openConverter`.

Text layout: there is no minikin, Skia or HarfBuzz to link, so the 12
`StaticLayout` natives live in the graphics facade as a greedy line breaker
over the FreeType widths: breaks after space runs, a forced break inside a word
wider than the line, tab stops and indents, no hyphenation. `advance()` now
sums the same per char widths, so layout and measuring agree. Proof: four new
`facade gfx` checks (wrap, long word, empty text, DynamicLayout), and the live
Prober counter now changes through the app's own `OnClickListener` (9 taps, 9
bumps on the panel). Details: devices/classic/sessions/2026-11-06-a9-natives.md.

## A9: the AOSP Calculator runs on the panel (2026-11-06)

The first real Android app, unmodified: the AOSP 6.0.1 Calculator with its
arity evaluator and the support library ViewPager. Each trace named the next
gap, in this order: a PackageManager for EditText, Region, getTextBounds,
PorterDuff xfermodes, Double.parseDouble (patch 0105), the spell checker
service, ViewRootImpl's Choreographer for postOnAnimation, Matrix.mapRect, and
for CLR the RenderNodeAnimator behind the circular reveal (finished on start,
as there is no RenderThread). Real touch needed the MotionEvent and
VelocityTracker natives over libinput (patch 0104). The square panel gets the
app's landscape layout through a build.prop knob, because the phone portrait
one clips at 360x360 dp. Details:
devices/classic/sessions/2026-11-06-a9-calculator.md.

## NOD-31 W phase 1 + NOD-33 live keys (2026-12-19)

The real ViewRootImpl window path ran on the Q20: `facade window` passes on
the Prober (6/6) and the Calculator (2/2), AOT and -Xint, frames pulled back
as PNGs and verified by pixel. Two blockers fixed: the fake IWindowSession's
`addToDisplay` must return ADD_FLAG_APP_VISIBLE (setView feeds it into
mAppVisible; getHostVisibility() reports GONE without it, so the traversal
lays out but never draws and never reschedules), and `Activity.mDecor` must
be set before makeVisible (stock does it in handleResumeActivity:3164, which
the facade replaces). graphics_facade gained drawLine + Path get/setFillType.

Live kiosk (navigator retired, compositor resident in the trusted
ls-oom-adj.sh carrier): the Q20's Back key is sym 0xf232, Menu 0xf067,
letters unicode. Real keys typed "hello hi hello" into a live NotePad note
and Back saved it - the T5 exit minus the trackpad. The optical trackpad
arrives as event type 15 (click = buttons=1) but its motion delta is not
exposed on the WM context (POSITION/SOURCE_POSITION/JOG_COUNT/INPUT_VALUE/
MOUSE_WHEEL all zero); an INPUT_PROVIDER-context probe is next. Full record:
devices/classic/sessions/2026-12-19-nod31-window-nod33-keys.md.
