# CMake for all C++, including the UI app

All C++ (Core, Payload, tests and the Qt Quick UI app) builds with a single CMake project, deviating from the qmake6 + PKGBUILD convention of Omarchy apps. The Payload must cross-compile to 32-bit Windows (MinGW) next to native Linux targets, clang-tidy needs `compile_commands.json`, and `offsets.h` is generated before compiling; qmake handles none of these well and is in maintenance mode.

## Considered Options

- qmake6 everywhere: simplest today, but cross-compiling the Payload and wiring clang-tidy need workarounds.
- qmake6 for the app, CMake for the rest: no app migration, but two build systems and awkward code sharing with the Core.
