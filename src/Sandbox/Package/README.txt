Lattice Sandbox
===============

The demo scene of Lattice, a game engine built in public:
https://github.com/LatticeEngine/engine

You need Windows 10 or 11 (64-bit) and a graphics card with Direct3D 12 or Vulkan 1.3.


Starting it
-----------

Open lattice_app.exe. Windows may show "Windows protected your PC", because the program is not signed: choose
"More info", then "Run anyway".

It uses Direct3D 12. To use Vulkan, open a terminal in this folder and type:

    .\lattice_app.exe -vulkan


Controls
--------

Left button + drag   turn around the scene
Wheel                come closer, or move away
Up, Down             move the sun
1, 2, 3              the sun, the bulb and the torch, on or off
4                    automatic exposure, on or off
5                    anti-aliasing, on or off
6                    draw the scene at 100, 67 or 50 % of the window
7                    sharpness, on or off
8                    shadows, on or off
9                    screen reflections, on or off
0                    the panel in the corner, on or off
F1                   the log, on or off
Escape               quit

The button in the panel turns the sun on or off, as 1.

In the log, the buttons choose the messages that are shown, and "Search" finds a text. Click on a line, or drag over
several ones, then Ctrl+C to copy them.


Licenses
--------

They are in the folder "licenses". The DLLs next to the program are the C++ runtime of Microsoft.
