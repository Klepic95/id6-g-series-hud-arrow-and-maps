# iDrive 6 G-series: CarPlay arrows and maps in the cluster + HUD

Apple CarPlay navigation in the instrument cluster and the head-up display of an iDrive 6 (NBT Evo) G-series BMW:

- **Turn arrows**: CarPlay's turn-by-turn directions as native arrows in the cluster and HUD (st1ng's CarPlay Advanced, HUD mode).
- **CarPlay map**: the iPhone's live map (Apple Maps, Google Maps, ...) in the cluster map window and the HUD, with its own
  zoom, remembered across routes, app switches and restarts.
- **iDrive menu** (CarPlay Advanced Settings), every row applies at once:
  - *CarPlay directions in HUD*: the arrows
  - *Map in cluster instead of arrows*: the map; when no map is available (e.g. the iPhone withdraws it during a route)
    the arrows take over automatically, and the map comes back when there is nothing else to show
  - *Map zoom in* / *Map zoom out*: the zoom of the cluster map (the centre screen is not affected)
  - *Map with turns and street names*: the iPhone's cluster page with the turn card (off by default)

## Tested on

| | |
| --- | --- |
| Car | BMW **G30** 520d xDrive, **2018** |
| iDrive | **iDrive 6**, NBT Evo, software **ID5_2307** (iDriveDeck profile Y23236I) |
| Displays | digital instrument cluster (KOMBI) + head-up display |
| Phone | iPhone, wireless CarPlay, Apple Maps and Google Maps |

On a **same or similar** car (G-series with iDrive 6 / NBT Evo, digital cluster, HUD, CarPlay):
- **Arrows and the menu** install through st1ng's installer, which checks the head unit itself and supports iDrive 5 and 6.
- **The map** is installed only when the head unit's CarPlay software is exactly the tested build: the installer checks it
  by hash (`sh maptool.sh firmware-ok`). On another build the map step is skipped safely (nothing changed for it), and the
  arrows and menu still work.

## What you need

- **SSH enabled** on the head unit, and its root password (e.g. with an SSH unlock tool).
- A laptop connected to the car with an **ENET cable** (OBD port). The installer finds the head unit by itself
  (`169.254.199.119` or `169.254.199.99`); another address: `--host root@<ip>`.
- **Nothing else to prepare on the computer.** Before anything touches the car, the scripts check every prerequisite and
  install what is missing:
  - **Windows**: `install.cmd` (and the other `.cmd` files) checks for WSL (Windows Subsystem for Linux) with a Linux distro
    and offers to install WSL with Ubuntu (Windows asks for administrator approval; restart and run it again afterwards).
  - **Linux side / Linux / macOS**: `tools/prereqs.sh` checks `ssh`, `ssh-keyscan`, `ksh`, `sha256sum`, `od`, `awk`, `sed`,
    `cmp` and the other basics, and installs missing ones with apt, dnf/yum, zypper, pacman, apk or Homebrew.
- Car: ignition on (engine may run), selector in P, iDrive awake, iPhone connected to CarPlay.

## Install (and update)

Windows: double-click **`install.cmd`**. Linux / macOS / WSL shell: `sh install.sh`.
It asks for the head unit's root password once (or reads `HU_PASSWORD`); the password is never stored.

1. **st1ng's CarPlay Advanced** in HUD mode, with this repo's menu rows and map-aware arrows (`st1ng/plugin`). Its installer
   backs up everything it replaces in `/var/opt/carplay-advanced-backups` on the head unit and in `st1ng/BACKUP/` here.
2. **The CarPlay map** (tested CarPlay build only, see above): the hook `libcpmap.so` (preloaded into BMW's CarPlay process
   *Connectivity*), the map player `libmapplayer.so`, settings and one line in `/bin/start_screen.sh` (backed up, verified).
   Files: `/fs/sda1/mapproject`.
3. **First install only**: ticks *CarPlay directions in HUD* and *Map in cluster instead of arrows*, so it works right after
   the restart. Later runs keep whatever you set in the menu.
4. **Restart** of the head unit, then a check of the log.

Running it again **updates** to the repo's build and keeps all settings, including the saved zoom.

Options: `--dry-run` (checks only, nothing changed), `--no-restart`, `--map-only` (st1ng already installed), `--arrows-only`,
`--host root@<ip>`, and after `--` any option of st1ng's installer (e.g. `-- --cluster kombi`).

## Everyday

**`map-menu.cmd`** (or `sh tools/map-menu.sh`): update to this repo's build, restart, check, collect logs, zoom +/-, hook off,
uninstall, status. The same actions directly: `sh maptool.sh visit2-reboot | visit2-check | visit2-logs | zoom-in |
zoom-out | visit2-off | status`.

Settings (no rebuild, applied at the next restart): `car/cpmap.conf` on the PC, then *Update*. It must stay under 2000 bytes.
Main keys: `zoom_in` (zoom steps without a saved level), `zoom_delay_ms`, `withdraw_keep` / `withdraw_hold_ms` (map back when
nothing else shows), `keyframe_ms`, `turns_url` (e.g. `maps:/car/instrumentcluster/instructioncard` = turn card only), `enable=0`
(hook fully passive).

Safety net (`car/boot.sh`): a head-unit start counts as healthy when CarPlay connects through the hook or BMW's CarPlay
program has run with it for 2 minutes (so wake-ups from unlocking and starts without the iPhone are fine). After 3 starts in
a row that were not healthy - a real crash loop - the hook switches itself off and the car runs stock; after 20 such starts it
tries the hook again by itself (a false alarm heals without a laptop, a real problem costs at most 3 crashed starts per try).
`sh maptool.sh visit2-install` switches it on at once; `visit2-off` (map menu 5) switches it off for good, without retries.

## Uninstall

**`uninstall.cmd`** (or `sh uninstall.sh`): st1ng's original files back if needed, the boot line removed (byte-identical file
verified), st1ng's CarPlay Advanced uninstalled with its own installer, restart, then `/fs/sda1/mapproject` deleted.
`--keep-arrows` removes only the map.

## How it works

```
iPhone --CarPlay "stream 111" (the instrument-cluster display: H.264, encrypted)--> head unit
  libcpmap.so  hook inside BMW's Connectivity (LD_PRELOAD through a path-manager link made at boot):
               announces a 2nd display (800x480, "altScreen") to the iPhone, opens stream 111 inside the car's firewall
               range, decrypts it with BMW's own crypto, answers the iPhone's cluster UI commands (suggestUI / showUI),
               zoom (changeMapZoomLevel), and the menu rows' switch files
  libmapplayer.so  (NBT-AAD's G30 video path) decodes the stream and shows it in the KOMBI's factory map window
               -> cluster centre or HUD
  st1ng's librghook-kombi (in mm-ipod): CarPlay route guidance as KOMBI arrows; steps aside while the map is shown
```

The arrows and the map coordinate through small marker files in `/dev/shmem` (`carplaymap-wanted`,
`nbt-aad-kombi-nav.shown`), so exactly one of them owns the cluster's guidance window. More background and the history of
the car tests: `docs/PROJECT-NOTES.txt`.

## Repository layout

| Path | What |
| --- | --- |
| `install.*`, `uninstall.*`, `map-menu.cmd`, `tools/map-menu.sh` | entry points (`tools/find_host.sh` finds the head unit) |
| `maptool.sh` | laptop-side tool for the map (install, update, restart, check, logs, zoom, uninstall; `MAPTOOL_TEST_ROOT` = dry test) |
| `car/` | files for the head unit: `boot.sh`, `Connectivity.sh` (wrapper), `mapsvc.sh` (player service), `cpmap.conf` |
| `src/cphook/` | the hook (`cphook.c`) and stream receiver (`rx111.c`) |
| `src/aad/`, `src/ours/` | NBT-AAD's player sources and our entry / runtime for the freestanding build |
| `src/qnxsys/` | minimal QNX 6.5 declarations (build without the QNX SDK) |
| `build/out/` | prebuilt `libcpmap.so`, `libmapplayer.so` |
| `st1ng/` | st1ng's CarPlay Advanced with this project's changes; `st1ng/plugin/` = prebuilt plugin |
| `st1ng-switch/` | the menu/arrow files as a separate package (ours + st1ng's originals, hashes, patch) |
| `build/`, `tests/` | build scripts, checks, offline tests and self-tests |

## Building and tests

Needs clang, ld.lld, llvm tools, python3 (with `cryptography`), ffmpeg (tests) - no QNX SDK:

```sh
bash build/build.sh            # libcpmap.so + libmapplayer.so -> build/out
bash build/rebuild_st1ng.sh    # st1ng's plugin with our changes -> st1ng/plugin
bash build/stage_switch.sh     # the st1ng-switch package
bash build/check_menu.sh       # menu ids, rows and texts
bash tests/run_rx111.sh        # stream receiver against an encoded test stream
bash tests/hook/run.sh         # the hook against a fake BMW library: /info, SETUP, stream, zoom, turns row, zoom memory
bash build/run_mapmode_tests.sh   # arrows <-> map hand-over
bash build/selftest_maptool.sh    # maptool install / revert / remove on a fake head unit
bash build/selftest_install.sh    # installer helpers: first-install menu defaults, firmware check, scripts parse
bash build/selftest_boot.sh       # the start-up safety switch: 2-minute healthy start, auto-off, retry after 20 starts
```

`build/check_imports.sh`, `build/selftest_update.sh` and `build/selftest_visit2.sh` also need files from the car:
`sh maptool.sh collect` (read-only) puts them in `carfiles/` (never committed).

## Licence

PolyForm Noncommercial 1.0.0 (`LICENSE`): personal and other non-commercial use only. See `NOTICE` for the parts by others
(st1ng's CarPlay Advanced, NBT-AAD) and their required notices. Use at your own risk; keep the backups.
