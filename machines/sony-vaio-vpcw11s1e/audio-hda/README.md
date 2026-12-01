# Audio: Intel HD Audio with WDMHDA

**WDMHDA 0.26** by Andrew Hoffman, an HD Audio driver for Windows 98 SE / Me,
included unchanged so Setup can install the sound with everything else.

## Why it is needed

- **Without it the VAIO is silent.** Its sound is an Intel ICH7 HD Audio
  controller (PCI `8086:27D8`) with a Realtek codec. HD Audio arrived years
  after Windows 98; neither Microsoft, Intel, Realtek nor Sony ever made a
  Windows 98 driver for it. The controller sits in Device Manager as "PCI
  Card" under Other devices and nothing plays.
- **WDMHDA is the one driver that makes it work.** It is a community driver
  written for exactly this gap, and the sound on this VAIO has run on it from
  the start of the project.
- **Why it is in this package.** The goal is one Setup that makes every device
  of the VAIO work. Sound was the only device still left to a separate
  download and a manual "Have Disk" install. Its MIT licence allows shipping
  it, so it is here, with its licence, and credited.
- **Why 0.26.** Earlier releases had a problem on this VAIO that 0.26 no
  longer shows, so 0.26 is the oldest version to use. Its changelog
  (`vendor/WDMHDA-0.26/CHANGELOG.txt`) lists what changed: 0.25 fixed a freeze
  during installation, 0.24 removed blips and crackles, 0.26 fixed codec
  handling and the use of processor instructions it had not checked for.
- **Why we did not write our own.** Nothing to gain: the driver exists, works
  here, is maintained, and its source is open.

## Whose it is

Not our work. Project and source:
<https://github.com/andrew-hoffman/WDMHDA> (release `0.26`, 2026-11-12).
MIT licence: `vendor/WDMHDA-0.26/LICENSE`, shipped next to the driver as
`LICENSE.TXT`. Problems with the sound itself belong in that project's issue
list; problems with how Setup installs it belong here.

| File | SHA-256 |
|---|---|
| `HDA.sys` | `2090d7d2cb986f96699e63493afe026fd267710045b7982cd61d410bd8f26b88` |
| `HDA.inf` | `3eb915459783542b48b4a246f2630ffef0b37e7704fb179f13d1f0366aa6a089` |

Both are the files of `WDMHDA-026.zip`
(`92abaaf7c0ebdbd329725a05840221a291e8214fb289fa6a2b457dae27c1f87a`). Nothing
is built here: the top `build.sh` copies them to `Drivers\Audio-HDA`.

## Installing

Setup's row "Audio driver" (`setup/src/drvinst.c`, `fix_audio`): `HDA.sys`
goes to `WINDOWS\SYSTEM32\DRIVERS`, the INF to `WINDOWS\INF\OTHER`, and
Windows installs the controller from it at the restart. The INF asks for
Windows' own WDM audio support (`ks.inf`, `wdmaudio.inf`), so Windows may ask
for its CD. By hand: Device Manager, the "PCI Card" under Other devices,
Update Driver, Have Disk, this folder.

What the driver does and does not do (playback only, 16-bit stereo, one
stream) is in its own `README.md`.

## Updating

Replace the files in `vendor/` with a new release's, rename the folder, and
change the version and hashes here, in `build.sh` and in `fix_name` /
`fix_desc` (`setup/src/vaiosetup.c`).
