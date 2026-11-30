# Resource Dashboard

A Linux SDL dashboard with system graphs and a CAVA audio spectrum in one window.

- CPU shows total and per-logical-CPU utilization. Memory shows RAM and swap. Disk and network show rates in both directions. Each chart displays the last 60 seconds and a top-three process list. The network list covers observable TCP traffic, and the disk list uses I/O counters readable by the current user.
- Right-click to show, hide, or move any panel, including the spectrum. The bright green region numbers appear while the menu is open. CAVA-style layouts support up to five panels.
- F11 or double-click toggles fullscreen. Escape closes the menu when it is open. Q quits.
- The layout and fullscreen setting are saved separately from CAVA. When the old dashboard's saved layout is available, the first launch imports it.

## Build and run

The build needs a C compiler, CMake, pkg-config, the SDL2 development package and OpenGL development files. Install [upstream CAVA](https://github.com/karlstav/cava) separately for the spectrum. On Debian or Ubuntu the build packages are `build-essential cmake pkg-config libsdl2-dev libgl-dev`.

```sh
cmake -S . -B build
cmake --build build
./build/resource-dashboard
cmake --install build --prefix "$HOME/.local"
```

The install adds **Resource Dashboard** to the desktop app menu. The ordinary CAVA launcher is independent.

## CAVA integration

When the spectrum panel is visible, the dashboard runs the `cava` executable found on `PATH` and reads its [raw spectrum output](https://github.com/karlstav/cava#raw-output). It stops that child when the panel is hidden or the dashboard exits. Resource graphs can run without CAVA.

The dashboard reads display and audio preferences from the user's CAVA profile (`$XDG_CONFIG_HOME/cava/config`, or `~/.config/cava/config`). The child gets a separate temporary raw-mode config. The original profile is read-only. The SDL and SDL GLSL renderers are supported, including bundled shaders and shaders next to the selected profile in a `shaders` directory. If OpenGL cannot initialize, the window falls back to the SDL renderer.

```sh
resource-dashboard --cava /path/to/cava
resource-dashboard --config /path/to/profile --renderer sdl
```

To update CAVA, upgrade the package from your distribution or rebuild it from the [official repository](https://github.com/karlstav/cava) and restart the dashboard. The `--cava` option or `RESOURCE_DASHBOARD_CAVA` environment variable selects a particular executable.

The application reuses the dashboard and SDL rendering code developed in [CAVA PR #808](https://github.com/karlstav/cava/pull/808). See [LICENSE](LICENSE).
