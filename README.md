# RAM Altman

A terminal RAM monitor for Windows 10/11 that emails a system usage report after every
24 hours of running time.

> **Status: early version.** It compiles for Windows, but has not yet been run on a Windows PC.

## Features
- Live RAM, CPU, commit memory, disks and a 60-second RAM graph
- Report with PC details and average and peak usage, sent to an address you choose
- Unsent reports are kept and retried
- Email password stored in Windows Credential Manager

## Build (Windows)
Needs MinGW-w64 GCC, CMake and Git.

    cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel
    cmake --build build

The program is `build\rammon.exe`.

## Use
On first run, enter the SMTP server and port, your sender email, its app password
(for Gmail: a Google App Password) and the address that receives reports.

Keys: **S** save, **E** email now, **B** save and email, **C** settings, **Q** quit.

Sleep and power-off time do not count towards the 24 hours. Keep the window open or minimised.
Settings and reports are in `%LOCALAPPDATA%\RamMonitor`.

## Python version
The original dashboard is in `ramaltman.py` (`pip install psutil`, then `python ramaltman.py`).

## Third-party
Uses [libcurl](https://curl.se/); see `LICENSE-libcurl.txt`.
