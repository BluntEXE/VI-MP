# ViceHook in VI:MP

The base that joins `vimp.asi` to the game: it calls the game's natives, runs our script on the game's thread, draws
over the game and reads the keyboard. VI:MP keeps it here as its own source and changes it here, in ordinary pull
requests.

- **Where it comes from:** [ACDevkit/vicehook](https://github.com/ACDevkit/vicehook), branch `larp-support`, commit
  `ca2620d665cec897908921f0de695bd77e7951a2`. Copyright (c) 2026 Ethan Aldrich, MIT ([LICENSE](LICENSE)); the notices
  of what it carries are in [NOTICE.md](NOTICE.md). Both stay with the code and go into every release.
- **What VI:MP changed when it was brought in** (each had been a patch in `third_party/vicehook-patches`):
  1. the overlay keeps drawing over the game when it is not in front, and repaints only what changed;
  2. the overlay test passes the full frame's origin;
  3. Insert no longer reloads the plugins (the console's `reload` does);
  4. a native that faults gives back the lock the natives share (`src/native_lock.h`).
- **What was not taken:** nothing was left out. Its menu, tools and tests are here too; VI:MP ships only
  `ViceHook.dll` and the loader, `xinput1_4.dll`.

Build it with `tools\build-vicehook.ps1`. MinHook 1.3.3 is fetched when CMake configures it.

A fix made upstream does not arrive by itself: compare with the commit above and port it by hand. Changes to files
that came from upstream keep its MIT licence.
