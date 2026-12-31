# Tabled

Known issues accepted for now, to come back to. Each says what's known, so picking it up
again starts from there.

## A lag spike about 6.6 seconds after going fullscreen

**What happens.** About 6.6 s after an island's window comes to cover the whole display,
frames drop to about 15 FPS for roughly 3 s, with one freeze of about 0.7 s, then it runs
smoothly again. It happens once per switch to fullscreen, on the same schedule every time.

**Where it comes from: outside the app.** A minimal Vulkan program that only clears the
screen, and a minimal Direct3D 11 one, both reproduce it exactly when covering the display. A
Godot 4.7 game of the owner's, rendering on the RTX 4070, shows the same pattern fullscreen.
At the stall, the AMD iGPU (which drives the display, whichever GPU renders) runs a GPU job
for about 3 s that stalls presents. Windows then resets the GPU engine and logs a
LiveKernelEvent 141 (video engine timeout). AMD Software's service (`AMDRSServ.exe`) is
busy on the GPU's compute engine during the stall and is restarted after it. With AMD Software
fully closed (`RadeonSoftware`, `cncmd`, `AMDRSSrcExt`, `AMDRSServ` and `amdow`; the last two
need administrator rights), the Godot game ran fullscreen 5 times out of 5 with no spike and no
new 141, where both runs just before had it. So the cause is something in AMD Software; which
process or feature isn't known, and the iGPU rendering with it closed hasn't been tried. The
machine has logged these 141 resets since June 2026, before this project began. AMD's recording
is probably not the feature at fault: its registry setting (`HKCU\Software\AMD\DVR`,
`DvrEnabled`) is 0.

**What triggers it, and what doesn't.**

| Condition | Spike |
|---|---|
| Window at 1280×720, or maximized (3440×1351) | no |
| Borderless fullscreen, or a borderless window covering the display | yes |
| Exclusive fullscreen (SDL display mode, or `VK_EXT_full_screen_exclusive`) | yes |
| FIFO or immediate presenting; stats overlay on or off | yes |
| Rendering on the RTX 4070 eGPU, display still on the iGPU | mostly yes; some runs smooth |
| The same, with AMD Software fully closed | no (5 runs) |

**Workaround.** AMD Software doesn't start with Windows on the owner's machine: its scheduled
tasks `StartCN` and `StartDVR` are disabled, and the driver works without it. Where it's running,
play windowed or maximized. Open it before trying to reproduce the spike, or fullscreen will
look smooth.

**To try when picking it up** (each needs the owner, since it changes settings or needs
administrator rights):

1. With AMD Software open, turn its features off one at a time (In-Game Overlay first,
   then HYPR-RX, Anti-Lag, Chill, Boost, Fluid Motion Frames, Radeon Super Resolution, Image
   Sharpening), two or three 15 s fullscreen runs each, rendering on the iGPU, where the spike
   comes every time.
2. Open a dump from `C:\Windows\LiveKernelReports\WATCHDOG\` in WinDbg (`!analyze -v`) to
   see which engine and process timed out.
3. Update AMD Software (26.5.2) and its driver (32.0.31007.5012).
4. Run a known game borderless and look for the same stretch at about 6.6 s, and a new 141
   in Reliability Monitor.
5. Disable Multi-Plane Overlay (`OverlayTestMode=5`, then reboot), as a separate test.

The app's slow-frame report (logged whenever a frame runs far over budget) and the
`--fullscreen`, `--uncapped` and `--no-stats` options are the tools for measuring it.

## Water costs more than the floor allows at full window

**What happens.** Water Lab at 3440×1440 with its whitecaps runs at about 25 FPS on the iGPU,
under the floor of 30. That was seen while the machine was shared, so it's only an indication.
Nearly all of the cost is the water's pixel shader.

**Savings found and not taken**, each with a visual cost:

- **Following each sight line through the ripples in five steps, not eight** (`steps` in
  `water.slang`): about 3.5% of the work per pixel. It misses some ripples, so thin dark gaps
  between them fill in, and the middle and far water comes out a few percent brighter; it shows
  most in the sun's path under a low sun. The owner compared the two and kept eight.
- **Shading the water once per pixel**, after its mesh is laid down in depth: 17% of its shader
  runs are pixels shaded more than once where triangles meet, under 4x anti-aliasing. It would
  cost the smooth edges of crests against the water behind them, and is a change to the renderer.
  Not built.
