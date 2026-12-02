WIN98PC - DRIVERS AND PROGRAMS FOR WINDOWS 98 SE
Sony VAIO VPCW11S1E; a Samsung Atom N450 netbook (in progress).
Unofficial. MIT licence (LICENSE.TXT); the sound
and display drivers by others keep their own (in their folders).

Windows 98 SE has to be installed with Windows 9x QuickInstall
(https://github.com/oerg866/win98-quickinstall): that is the only
supported way.

INSTALL
  1. Copy this whole folder to C: first (reading the USB stick can
     freeze the netbook).
  2. Run SETUP.EXE. Untick what you do not want, click Install.
  3. Restart. Windows finds the devices again and installs their
     drivers. It may ask for the Windows 98 CD or one more restart. A
     fixed IP address has to be entered again.

UPDATE
  Run the new version's SETUP.EXE the same way. Settings and saved
  Wi-Fi networks are kept.

REMOVE
  Add/Remove Programs > WIN98PC Devices for Windows 98, or
  SETUP.EXE /uninstall.
  No: the programs only. Yes: everything, the drivers too.
  Pictures and videos in My Documents\Camera are always kept.

PROGRAMS (Start > Programs > WIN98PC)
  Network Tray    Wi-Fi: click the network icon next to the clock, pick
                  a network, Connect. Open, WEP and WPA2-Personal.
                  Wi-Fi goes off while the network cable is in.
  BtTray          Bluetooth: finds devices; pairs and connects mice and
                  keyboards (new, not yet tried with a real one).
                  Bluetooth 2.1 only, no Low Energy devices.
  Camera          the live picture. Space takes a picture, R records
                  video, into My Documents\Camera.
  Laptop Manager  the chip icon next to the clock: processor speed and
                  temperature, the battery icon, Fn Lock, the card
                  drives (M: Memory Stick, S: SD card).
  FnKeys          Fn+F2 mute, Fn+F3 / F4 volume, Fn+F5 / F6 brightness.

DRIVERS (in the Drivers folder)
  Wi-Fi, Ethernet, Bluetooth, camera, SD card, Memory Stick, sound
  (WDMHDA by Andrew Hoffman, MIT), display (Velocity9x by Michael Dale,
  GPL 3) and the system devices.
  After the display driver Windows starts in 640x480: choose the
  resolution in Display Properties.
  ATHLOOK.EXE and ALCLOOK.EXE, in the Wi-Fi and Ethernet folders, show
  how that driver started.

IF SOMETHING GOES WRONG
  - Windows hangs at startup after Setup: press F8, "Command prompt
    only", then delete C:\WINDOWS\SYSTEM\IOSUBSYS\RICOHSD.MPD (or
    RICOHMS.MPD) and restart.
  - No desktop after the display driver: Safe Mode (F8), then follow
    Drivers\Display-Velocity9x\RECOVER.TXT.
  - Windows stops while starting after the network drivers: Safe Mode,
    remove the adapter in Device Manager, restart, run Setup again.
  - "Code 12" on the Wi-Fi card: Device Manager > Ports > remove
    COM1 / COM2, restart.
  - A program misbehaves: exit it and start it again with /log; it
    writes a .LOG file next to itself.
