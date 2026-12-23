# MicroLink in Meck

From https://github.com/CamM2325/microlink, commit ebfd26a, folder
`components/microlink`. MicroLink is under the MIT licence (LICENSE); the WireGuard
part keeps its own BSD-3-Clause licence in its source files.

Used only by the Tailscale repeater builds (`meck_max_remote_repeater` and
`meck_4g_tailscale_repeater`).

Changed from the original:

- `include/ml_cellular.h`, `src/ml_cellular.c`, `src/ml_at_socket.c`: a count of the
  bytes sent and received over 4G, for the admin page.
- `src/ml_cellular.c`: sends `AT+CTZU=1` before the modem registers, so that the phone
  network's time and time zone are taken.

Added, to build with PlatformIO:

- `library.json`
- `include/ml_build_config.h`: the settings that menuconfig gives an ESP-IDF project.

Left out: `CMakeLists.txt` (two) and `idf_component.yml`, which only ESP-IDF uses.
