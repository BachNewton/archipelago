# Tabled

Known issues accepted for now, to come back to. Each says what's known, so picking it up
again starts from there.

## A lag spike about 6.6 seconds after going fullscreen

**What happens.** About 6.6 s after an island's window comes to cover the whole display,
frames drop to about 15 FPS for roughly 3 s, with one freeze of about 0.7 s, then it runs
smoothly again. It happens once per switch to fullscreen, on the same schedule every time.

**Where it comes from: outside the app.** A minimal Vulkan program that only clears the
screen, and a minimal Direct3D 11 one, both reproduce it exactly when covering the display.
At the stall, the AMD iGPU (which drives the display, whichever GPU renders) runs a GPU job
for about 3 s that stalls presents. Windows then resets the GPU engine and logs a
LiveKernelEvent 141 (video engine timeout). AMD Software's service (`AMDRSServ.exe`) is
busy on the GPU's compute engine during the stall and is restarted after it, so it is the
likely owner of the hung work, though that's inferred from performance counters, not
proven from a dump. The machine has logged these 141 resets since June 2026, before this
project began.

**What triggers it, and what doesn't.**

| Condition | Spike |
|---|---|
| Window at 1280×720, or maximized (3440×1351) | no |
| Borderless fullscreen, or a borderless window covering the display | yes |
| Exclusive fullscreen (SDL display mode, or `VK_EXT_full_screen_exclusive`) | yes |
| FIFO or immediate presenting; stats overlay on or off | yes |
| Rendering on the RTX 4070 eGPU, display still on the iGPU | mostly yes; some runs smooth |

**Workaround.** Play windowed or maximized.

**To try when picking it up** (each needs the owner, since it changes settings or needs
administrator rights):

1. Quit AMD Software fully, then run fullscreen for 15 s. No spike confirms it; then turn
   its features back on one at a time (In-Game Overlay first, then HYPR-RX, Anti-Lag,
   Chill, Boost, Fluid Motion Frames, Radeon Super Resolution, Image Sharpening).
2. Open a dump from `C:\Windows\LiveKernelReports\WATCHDOG\` in WinDbg (`!analyze -v`) to
   see which engine and process timed out.
3. Update or roll back the AMD driver (package 26.10, driver 32.0.31007.5012).
4. Run a known game borderless and look for the same stretch at about 6.6 s, and a new 141
   in Reliability Monitor.
5. Disable Multi-Plane Overlay (`OverlayTestMode=5`, then reboot), as a separate test.

The app's slow-frame report (logged whenever a frame runs far over budget) and the
`--fullscreen`, `--uncapped` and `--no-stats` options are the tools for measuring it.
