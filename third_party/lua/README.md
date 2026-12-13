# Lua 5.4.9 (vendored)

Library sources from the official release, used by ShadesMenu's Lua script runner
(`src/features/lua_scripts_fx.cpp`). Unmodified except for one change, marked "ShadesMenu" in the file:

- `src/lstrlib.c`: the pattern matcher counts its `do_match` calls and raises a Lua error
  ("pattern too complex") after `SHADES_MAXMATCHSTEPS` (4,000,000) in one `find` / `match` / `gmatch` / `gsub`
  call. A backtracking pattern could otherwise freeze the game, because the runner's instruction budget
  does not see time spent inside C library functions.

- Source: https://www.lua.org/ftp/lua-5.4.9.tar.gz (released 2026-08-10)
- SHA-256 of the tarball: `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`
- License: MIT (see `LICENSE`, copied from the notice at the end of `src/lua.h`)
- Taken: everything in the tarball's `src/` except `lua.c`, `luac.c` (stand-alone programs) and `Makefile`.

`build.ps1` compiles `src/*.c` as C (setjmp/longjmp error handling) into `build/lua/*.obj` and links
them into `ShadesMenu.asi`. To update, replace `src/` with a newer 5.4.x release, re-apply the `lstrlib.c` change and change the lines above.
