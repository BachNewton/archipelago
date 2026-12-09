# Client

The app: the launcher, and the entry point that runs an island on its own.

- The launcher is a plain interface (an `App`): no 3D scene, physics or debug tools.
- Starting an island must bring it to the front, and quitting one must bring the launcher
  back to the front. Windows only lets the program in front pass the front on, so the
  launcher hands it to the island it starts and hides once the island has focus, and the
  island hands it back as it quits (`--return-focus-to`).
- Updating only happens while the launcher is open: it checks the build's GitHub releases on a
  thread of its own, downloads a newer version, and restarts into it when the player chooses.
  Nothing of the app runs when it's closed. Copies Velopack didn't install (development builds)
  don't update. The launcher always says where updating stands, on a line of its own under the
  islands: quiet while checking, up to date, offline or unable to check, or in a copy that doesn't
  update, and bright for a new version downloading or ready. With no connection it tries again every half minute; any other
  failure, such as GitHub refusing for being asked too often, it leaves alone.
- Islands' downloads are cached in the player's local app data (`%LOCALAPPDATA%\<studio>\<build
  name>\cargo` on Windows, `~/.cache/<build name>/cargo` on Linux), not the roaming profile:
  anything there can be downloaded again.
- The release build is a windowed program, with no console; started from a terminal it still
  writes its log there.
- In the dev build the launcher runs from a copy (`bin/launcher/`) and starts islands from
  another (`bin/island/`), so the app can be rebuilt while either runs. It rebuilds the
  whole app before each start, and an island quitting with `kRestartExitCode` (F5) is
  rebuilt and started again.
