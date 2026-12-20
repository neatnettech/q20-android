# Rooting the Q20 from macOS — the complete runbook

Proven 2026-10-30 on a BlackBerry Classic (SQC100, BB10 10.3.3.3216, MSM8960).
End state: `ssh -p 2225 root@<device>` is a real uid-0 shell. All steps run
from macOS; the only Windows-era tool left behind is cap.exe.

## Why this works (the model)

- The bootloader verifies the IFS (kernel); `rfs_validator` in the IFS
  accepts *unsigned* OS/radio images ("normal for non-signed builds"), but a
  modified rcfs can't reach the device anyway: the loader's Complete(40C0)
  commit gate (NV items 0x2819/0x2852 + a payload struct) rejects it, and
  even committed changes are rolled back. So root does NOT come from the
  rcfs. Only the UFS (user partition) flashes and boots unmodified.
- Pathtrust gates exec by **dev/ino**, not just path. Files we create
  anywhere (including our own mounts and new files in the Android dir) are
  untrusted for a root exec; the *existing* Android-subsystem inodes with
  overwritten content are trusted. That is Oleksandr's ls-oom-adj.sh trick.
- The switchzone `sz` installer job runs `/base/scripts/ota_info_pps.sh` as
  root. Redirect that path to a trusted inode and the payload runs as root.

## Prerequisites (once per machine)

- Python 3 with `pyusb`; libusb (`brew install libusb`).
- Device artifacts in `~/q20-flash/`: `OS.signed.unsigned` (the UFS-carrying
  OS container with the getroot package baked in), `radio.signed`, and the
  Classic RAM loader (also in `tools/flash/`).
- The local door tooling (`runtime/qnx-shims/door/`) for device SSH; the
  device's Dev-Mode password (default `<device_password>`).

## Step 0 — flash (needed once per root session)

Power off → unplug → **one brief power press → plug in** (the bootrom ritual;
a fresh `0fca:0001` appears). Then:

```sh
tools/flash/flash_retry.sh ~/q20-flash/OS.signed.unsigned ~/q20-flash/radio.signed
```

(~10 min. `~/q20-flash` is a symlink to the WD500 offload drive.) Boot the
device normally, re-enable Development Mode + WiFi. This first boot mounts
`/q` (the getroot uid/gid helper set) — the helpers are gone after any
reboot, which is why this step repeats per session.

Recovery-era gotchas: the door only answers USB peers; pin the Mac's USB
iface with `tools/flash/q20usb-net.sh` (one sudo, see its header); the door
session brings the devmode sshd up on 22 on ALL interfaces; after every
reflash the device re-keys sshd, so clear `~/.q20/known_hosts*` first.

## Step 1 — the chain

```sh
Q20_IP=192.168.1.184 tools/root/chain.sh
```

It builds the QNX6 symlink image + the package locally, stages the payload
into the trusted carriers (`u_apps`), installs the shadow package via the
installer queue (`u_upd`), and fires `sz`. The switchzone **drops
dev-mode+SSH** each time (known, session 7o) — re-toggle Development Mode
afterwards to restore devuser access.

## Step 2 — root shell

```sh
tools/root/q20ssh-root            # the wrapper - use it
```

or the long form (the cipher list is MANDATORY: the QNX OpenSSH 6.2 build's
aes128-gcm is broken and modern clients prefer it, killing the connection
right after KEXINIT - so give an explicit list, never "+"):

```sh
ssh -p 2225 -i ~/.q20/id_rsa_q20 \
    -o StrictHostKeyChecking=no -o UserKnownHostsFile=$HOME/.q20/known_hosts_root \
    -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa \
    -o KexAlgorithms=+diffie-hellman-group14-sha1 \
    -o Ciphers=aes128-ctr,aes128-cbc -o MACs=hmac-sha1,hmac-sha2-256 \
    root@192.168.1.184
```

Note the root sshd has a bare PATH - prefix
`export PATH=/base/bin:/base/sbin:/base/usr/bin:/base/usr/sbin:/bin:/sbin:$PATH`
in remote commands.

If the devmode sshd (port 22) is down, start a devuser one as root (not
persistent - dies at reboot):

```sh
q20ssh-root 'export PATH=...; /usr/sbin/sshd -p 2222 -o AllowUsers=devuser \
    -o AuthorizedKeysFile=/accounts/devuser/.ssh/authorized_keys \
    -o HostKey=/etc/ssh/ssh_host_rsa_key -o PasswordAuthentication=no \
    -o Protocol=2 -o StrictModes=no'
# plus: install ~/.q20/id_rsa_q20.pub as /accounts/devuser/.ssh/authorized_keys
```

The payload embeds the pubkey from `~/.q20/id_rsa_q20.pub`; edit
`tools/root/ota_info_pps.sh` if your key differs.

## Reconnecting after a reboot — the 2026-12-19 lessons

1. **WiFi is the #1 gotcha.** After any boot the device does NOT auto-rejoin
   WiFi until unlocked; `ping` is useless (ICMP dropped). The door (4455),
   the devmode sshd (22) and the root sshd (2225) are all reachable over
   WiFi once it is up — the door answers on the WiFi IP too, not just USB.
2. **`shutdown -f` on QNX powers the device OFF** — it is not a reboot. Use
   the BB10 power menu (hold power → Restart) for a clean reboot.
3. The repo moved to the WD500 drive; a symlink keeps old hardcoded paths
   alive: `ln -s /Volumes/WD500/github/q20-android /Users/piotrpestka/github/q20-android`
   (`runtime/qnx-shims/door/qrun.sh` and `tools/flash/{flash_test.sh,resume_flash.py,qrun.sh}`
   still carry the old path).
4. chain.sh dies with exit 1 at the sz step (the switchzone drops dev-mode+
   SSH mid-script — expected). Judge success by the payload log, not the
   exit code: `/tmp/q20-rooted` + `/tmp/q20-payload.log` ("payload v8
   finished") and port 2225 up.
5. The sequencing gotcha, re-confirmed: after the chain, `/accounts/devuser/
   q20final_dir` does NOT exist on a fresh flash. Unpack the bar there and
   copy to `/var/android/q20final` (as root), or the next boot's install
   fails and the chain never self-heals. The three jobs re-arm themselves
   (payload step 3+4).
6. Post-chain, re-toggle Development Mode on the device to restore the
   devuser door channel (the sz dropped it).

## Reconnecting after a reboot — the 2026-12-20 lessons

1. **The door's wired check is flaky per boot**: on 12-19 the WiFi IP worked;
   on 12-20 it rejected with "A network error occurred" and only the USB IP
   (169.254.0.1, with the Mac pinned to 169.254.0.2/30) worked. When the
   WiFi door fails, run the chain with `Q20_IP=169.254.0.1` (the USB).
2. **The panel's composition freezes after repeated navigator-kill kiosk
   sessions** — even fresh probe windows stop reaching the display (the old
   frame stays). A clean reboot restores it. Keep kiosk sessions short and
   reboot cleanly afterwards.
3. **The v8.1 self-heal is still fragile**: it failed after the 12-20
   restarts (a second restart mid-boot-dance may consume the jobs). The
   recovery is the proven reflash + chain route (~30 min). The root cause
   of the intermittent self-heal failures remains open.
4. The reflash restores the Oct-era `/accounts/devuser` snapshot — the
   runtime tree AND the boot image are gone each time. Restage (the tar
   push) + `sh run_core.sh boot13` (~10 min) after every reflash.
5. **The self-heal CAN work clean**: the 12-20 evening restart (payload
   restored into the carrier BEFORE the reboot, single restart, no
   second one mid-dance) healed fully: sshd on 2225, v8 finished, all 3
   jobs re-armed. The job count reads 1 briefly after boot — the re-arm
   is a delayed background step (~1 min); it settles back to 3. The two
   earlier failures were probably the compositor still in the carrier at
   reboot time and/or a restart mid-dance. Rule: always `cat
   tools/root/ota_info_pps.sh` into the carrier and wait for the 3 jobs
   BEFORE rebooting. The switchzone fire drops devmode (port 22) on
   every boot; re-toggle if the door channel is needed.
6. **The delayed re-arm can still lose a job**: deckard may consume the
   re-written install job (`job.q20final`) after the payload's 90 s
   delayed re-arm lands (seen on the 12-20 evening boot: sz0+sz1
   present, q20final gone). Fix by hand after the deckard window (~5
   min post-boot): write the q20final job template from
   `tools/root/ota_info_pps.sh` (owner pps:pps, mode 664) into the pps
   upd dir. A v9 payload with a verify-and-rewrite loop is the proper
   fix (Option B material).

## Gotchas (all burned us once)

| Symptom | Cause | Fix |
|---|---|---|
| sz fails EACCES | payload 0644 in the qnx6 inode | mode 0x81ED (0755) |
| sz fails EPERM | payload at an untrusted dev/ino | symlink to an existing android-dir inode |
| sshd up, key denied | sshd_config lacks AuthorizedKeysFile (root $HOME != /root) | explicit `-o AuthorizedKeysFile=/root/.ssh/authorized_keys` |
| still denied | key file devuser-owned | StrictModes; write the key as root |
| red-blink after a flash | last session ended on a rejected Complete | flash radio.signed (clean commit) |
| bootrom stale | parked 0001 | ritual again; edge-detect in flash_retry.sh |

## Persistence (open)

Root, the shadow mount and the pathmgr symlinks are runtime-only — they die
at reboot. Re-root = Step 0 + Step 1 (~15 min). Boot-persistence candidates:
root-written `/var/pps` jobs (now writable as root) with a late-boot apply so
the `/base/scripts` shadow doesn't hide `startup.sh` mid-flight; or the
boot0-write path (session 7t + 7o: as root, patch the sdmmc driver's
partition-attached flag via `/proc/<pid>/as`, clear `B_PWR_WP_EN`, write
`bbss.insecure` at boot0 `0x35a98`). See
`docs/token-wall-and-device-access.md` sections 22-26 for the full history.

## Persistence (v7 self-healing, 2026-10-30 night)

The boot chain: three persisted installer jobs (job.q20final = the mount
package, job.q20sz0/job.q20sz1 = switchzone session::0/::1 - both fired to
cover the boot-time active-session race) -> deckard re-processes them at
every boot -> the mount lands -> the sz runs /base/scripts/ota_info_pps.sh
as root -> the v7 payload runs. The payload is self-healing: it re-arms the
three jobs fresh (no results), rebuilds the deckard unpack tree at
/var/android/q20final from /accounts/devuser/q20final_dir (deckard consumes
the tree on every install), and starts a kill-proof root sshd: the sshd
binary lives in the TRUSTED inode /var/exfat/fs-exfat.so (process name
"fs-exfat.so" - immune to `slay sshd` and the switchzone cleanup that kept
killing the plain sshd).

Sequencing gotcha that cost a reflash: the unpack tree must exist BEFORE
the first payload run (push /accounts/devuser/q20final_dir + cp to
/var/android/q20final right after chain.sh), otherwise the first boot's
install fails and the chain never self-heals.

## Persistence verified (v8.1, sustained)

Verified 2026-10-31: two consecutive cold reboots both returned root with
zero intervention (2225 up within ~90s of boot). The deckard consumption
semantics that broke v7: switchzone jobs are consumed at fire time AND the
install job's same-boot re-write gets re-processed and consumed - the fix
is a detached `sh -c 'sleep 90; re-write all three jobs'` helper (inline,
because an untrusted helper script hits the pathtrust exec gate even for
the interpreter path). The kill-proof sshd lives in the trusted inode
/var/exfat/fs-exfat.so under the name "fs-exfat.so".

Observed boot dance: 2225 up at ~+70s, one bounce at ~+2min (the second
sz job's payload run slaying+restarting sshd), one bounce at ~+3.5min
(the re-armed jobs getting one more deckard pass), then stable.

## A7 achieved + the navigator-kill recovery note

A7 (the app's first pixels on the Q20 display) is done end-to-end:
dalvikvm draws the Prober's real View tree -> Q20_DRAW_RAW frame file ->
facade_compositor (root, WM + power-manager contexts) posts it. With the
navigator retired, the decor stays on the panel (the "blink" under a live
navigator = its per-frame composition excludes unregistered windows; the
black screen after killing it = the navigator also holds the power role).
Killing the navigator trips the launcher's crash-loop protection: the next
boot may come up with no navigator (black UI). A CLEAN reboot restores it
(the navigator starts normally on a fresh boot). So: retire the navigator
only for the kiosk experiment, and always reboot cleanly afterwards.
