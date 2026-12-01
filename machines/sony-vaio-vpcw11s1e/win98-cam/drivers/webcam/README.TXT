VAIO BUILT-IN CAMERA FOR WINDOWS 98 SE
======================================

Unofficial. Not made or supported by Chicony or Sony.

W98CAM.SYS + W98CAM.INF    the camera driver ("Chicony USB 2.0 Camera")

Written for the VAIO VPCW11S1E's built-in camera. The driver also accepts
any other USB Video Class (UVC) camera, under the name "USB Video Camera";
that is untested. Such a camera must offer uncompressed (YUY2) video:
cameras that only send MJPEG give no picture.

The camera becomes a normal Windows 98 video capture device. Video for
Windows programs (NetMeeting, Camera in Start > Programs > Accessories, ...)
use it through Windows' "Microsoft WDM Image Capture"; DirectShow programs
see "Chicony USB 2.0 Camera" directly. Picture sizes: 320x240, 176x144,
160x120 and 640x480, in RGB 24-bit (any program), I420 (NetMeeting) and
YUY2.

INSTALLING
    VAIOSETUP.EXE installs it by itself (and Windows' video capture support
    when it is missing; Windows may ask for its CD for that), then restart.

    By hand instead, with Windows' own installer:
      1. Copy this folder (Drivers\Webcam) to the hard disk, e.g. C:\WEBCAM.
      2. Control Panel > System > Device Manager > Imaging devices >
         the camera > Properties > Driver > Update Driver.
      3. "Display a list of all the drivers in a specific location" > Next >
         Have Disk > Browse to C:\WEBCAM > OK > choose "VAIO Built-in
         Camera" > Next.
      4. If Windows asks for the Windows 98 CD (for KSPROXY.AX, VFWWDM.DRV
         or similar), insert it or browse to the folder with the Windows 98
         CAB files. Restart if asked.

USING IT
    Start > Programs > Accessories > Camera. If it shows "Microsoft WDM
    Image Capture" but no picture: Settings > Video Source... and choose
    "Chicony USB 2.0 Camera" there (Windows remembers it for every program,
    NetMeeting too). Settings > Video Format... changes the size.

NETMEETING
    Tools > Options > Video: "Microsoft WDM Image Capture" is the camera.

IF SOMETHING GOES WRONG
    Run DevScan and bring back DEVSCAN.TXT: the camera's line shows
    "Driver status" (how far the driver got) and the "CAMERA SUPPORT"
    section lists the files Windows has for cameras.
    If Windows does not start: F8, Safe mode, Device Manager, Imaging
    devices, remove the camera, restart.
