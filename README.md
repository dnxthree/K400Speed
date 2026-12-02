# K400Speed

The Logitech K400 Plus has a fundamental design flaw in the way it reports its mouse movement.  The mouse movement is reported in a range from -128 to 128 (8 bit signed integer), at a rate of 125hz. (8ms) Unfortunately this means that if the user moves more than 128 "points" during a 8ms window, the value wraps around from -128 to 128 (or the opposite), causing a problem commonly known as negative acceleration.

Unfortunately, while Windows 11 does allow the user to set different speed and acceleration settings for a mouse and a touchpad, the touchpad on the K400 Plus is detected as a mouse. Windows 11 does not allow two different speeds for two different connected mice.

This utility attempts to sidestep this problem entirely by automatically changing the windows pointer speed (and acceleration) whenever it detects movement on a K400 Plus touchpad, and then automatically setting it back to the previous settings whenever mouse movement is detected on any other device.

## Download

Grab the latest pre-compiled executable from the [Releases](https://github.com) page.

## Usage

1. Set your K400 Plus "Pointer Speed" value to a low setting (below 20% is recommended) in Logi Options+, or, alternatively, don't install Options+ at all.
2. Download `K400Speed.exe` from the latest release.
3. Run `K400Speed.exe`.
4. Click on the "Detect" button, and then move your K400 Plus touchpad.
5. Change the pointer speed and pointer acceleration to the desired setting for the K400 Plus.
6. Adjust the "Launch at startup" box as needed

This should sidestep the negative acceleration problem entirely.

## Building from Source

### Prerequisites
* Windows OS
* A C compiler supporting the Windows API (e.g., **MinGW-w64**. Built using MinGW-w64)

### Compile with GCC (MinGW-w64)
```bash
windres K400Speed.rc -O coff -o K400Speed_res.o
gcc -O2 -s -mwindows -municode K400Speed.c K400Speed_res.o -o K400Speed.exe -lcomctl32 -ladvapi32 -lshell32 -luser32
```

## AI Disclosure
This project was built with AI assistance (Claude Sonnet 5.5). The code was tested by the maintainer.

## License

This project is licensed under the MIT License—see the [LICENSE](LICENSE) file for details.

