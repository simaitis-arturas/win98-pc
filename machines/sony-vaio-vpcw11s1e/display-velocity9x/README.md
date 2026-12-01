# Display: Intel GMA 950 with Velocity9x

**Velocity9x 1.2.0** by Michael Dale, a display driver for Windows 98 SE,
included unchanged so Setup can install the screen with everything else.

## Why it is needed

- **Without it the screen is Standard VGA.** The VAIO's graphics chip is an
  Intel GMA 950 (945GSE, PCI `8086:27AE`). Intel never made a Windows 98
  driver for it, so Windows uses "Standard PCI Graphics Adapter (VGA)":
  640x480 in 16 colours, no acceleration.
- **Velocity9x drives this chip.** Its Intel package lists the GMA 950 on the
  945GSE as supported and run by its author: the panel's resolution in 8 and
  16 bit colour, DirectDraw, Direct3D, OpenGL 1.1 and Glide. The screen of
  this VAIO has run on it from the start of the project.
- **Why it is in this package.** The goal is one Setup that makes every
  device of the VAIO work. The screen was left to a separate download and a
  manual "Have Disk" install.

## Whose it is

Not our work. Project and source: <https://github.com/michaeldale/velocity9x>
(release `v1.2.0`, 2026-12-01, commit `905b6145facacab6a6b8847ab25b79495b7a13bc`).
Problems with the picture belong in that project (it has its own "Send
report..."); problems with how Setup installs it belong here.

**Licence: GPL 3** (`vendor/.../LICENSE`, shipped as `LICENSE.TXT`). That
allows shipping it, with two duties this folder takes care of:

- the licence text goes along, and
- whoever gets the driver must be able to get the source of that exact
  version: `SOURCE.TXT`, shipped next to the driver, names the tag and commit.
  If that repository ever went away we would have to offer the source
  ourselves.

It is shipped next to our own programs as a separate work; nothing of ours is
built from it or linked with it.

`vendor/velocity9x-1.2.0-intel-gma/` is the content of
`velocity9x-1.2.0-intel-gma.zip`
(`32c93d8c7f01f58d9329828de51f6c2a439ccb6bd4026730346ec83bb3bfffe7`), every
file checked against the `SHA256.TXT` inside, plus the project's `LICENSE`.
Nothing is built here: the top `build.sh` copies the folder to
`Drivers\Display-Velocity9x`.

## Installing

Setup's row "Display driver" (`setup/src/drvinst.c`, `fix_display`), offered
for the GMA 950 only:

- The ten files the INF would copy go to `WINDOWS\SYSTEM`. As in the INF,
  `GLIDE2X.DLL` and `GLIDE3X.DLL` do not replace a newer one from someone
  else (a 3dfx card's own).
- The INF goes to `WINDOWS\INF\OTHER` without its CopyFiles lines.
- **An adapter on another driver** is removed as Device Manager's Remove
  does; at the restart Windows finds it and installs it from the INF. The
  first start is in 640x480 with 256 colours: choose the resolution in
  Display Properties, which restarts once more.
- **An adapter that already runs Velocity9x** is not removed, so the
  resolution stays. The files are replaced at the restart, and Windows'
  installer writes the INF's entries that are not the adapter's own (the
  Display Properties page, OpenGL).

If no desktop appears: Safe Mode (F8), then `RECOVER.TXT` in the folder.
By hand: `INSTALL.TXT` in the folder.

Uninstalling "everything" removes the driver too; Windows then goes back to
Standard VGA. The driver's own diagnostics folder `C:\V9XDIAG` is left.

## Updating

Replace the folder in `vendor/` with a new release's Intel package and add
the `LICENSE`. Change the version, tag, commit and hash here and in
`SOURCE.TXT`, the folder name in `build.sh`, and the version in `fix_name`
(`setup/src/vaiosetup.c`) and in the plan's text (`setup/src/drvplan.c`). If
the INF copies other files than before, change `v9x_files[]` and the
`Display` line of `defs[]` in `setup/src/drvinst.c`, and `src_files[]` in
`setup/src/vaiosetup.c`.
