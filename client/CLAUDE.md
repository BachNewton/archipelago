# Client

The app: the launcher, and the entry point that runs an island on its own.

- The launcher is a plain interface (an `App`): no 3D scene, physics or debug tools.
- The home screen lists the islands grouped by kind, the groups side by side, each under its
  heading in as few columns of at most five as hold it, filled evenly, so the list fits a short
  window. Up and down go through them in order, column after column; left and right go to the
  next column over.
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
- The launcher's last item opens the credits page, a thank-you to the people whose work the app
  is built on: the art in the build's islands, the ideas the engine follows, the font, and the
  libraries linked in. The owner wants it to be courtesy, not compliance: each entry leads with
  who made it and what it gives The Archipelago, in plain words and all true, with no thank-you
  lines (the owner found them read as written by AI); the license notice comes after, set apart
  and quieter, only where a license asks for it to ship with the app. A list on the left chooses what the right shows; both scroll, by
  mouse wheel, PgUp and PgDn, or a controller's right stick and shoulder buttons. Each island
  credits its own artists in its `credits.toml` (see `islands/CLAUDE.md`), so the page shows only
  the build's islands. The ideas, font and libraries are in `credits/credits.toml`, their notices
  in `credits/notices/` (the font's is `engine/fonts/OFL.txt`), all built into the app. An idea is
  credited wherever the code follows it; one whose sample code the engine follows ships that
  code's notice too. A library's notice is its vcpkg port's copyright file
  (`share/<port>/copyright` in the libraries' folder, see `cmake/Dependencies.cmake`), less any part for files that don't
  end up in the app; adding a library to the app, directly or as another's dependency, adds it
  here too. Host-only tools, such as the shader compiler and the validation layer, don't ship and
  aren't listed. The list is what the Windows build links; Linux's isn't checked yet (curl there
  brings OpenSSL). A build of one island opens it directly, with no launcher, so it has no way to
  the page yet.
- Islands' downloads are cached in the player's local app data (`%LOCALAPPDATA%\<studio>\<build
  name>\cargo` on Windows, `~/.cache/<build name>/cargo` on Linux), not the roaming profile:
  anything there can be downloaded again.
- The release build is a windowed program, with no console; started from a terminal it still
  writes its log there.
- In the dev build the launcher runs from a copy (`bin/launcher/`) and starts islands from
  another (`bin/island/`), so the app can be rebuilt while either runs. It rebuilds the
  whole app before each start, and an island quitting with `kRestartExitCode` (F5) is
  rebuilt and started again.
