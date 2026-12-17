# Lua 5.4.9

The [official source archive](https://www.lua.org/ftp/lua-5.4.9.tar.gz)
was verified against the [Lua release index](https://www.lua.org/ftp/).
Its SHA-256 is `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`.

The files under `lua/` are unmodified C sources and headers from the archive's
`src/` directory. The command-line drivers, package loader, library initializer
and coroutine, debug, I/O and OS libraries are omitted. The MIT license in
`lua/LICENSE` comes from the copyright block of `lua/lua.h`.
