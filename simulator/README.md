## PC Simulator

Preview LVGL pages from `components/app_pages/` on your desktop using SDL2.

### Prerequisites

- CMake >= 3.10
- C compiler (gcc/clang)
- SDL2 development libraries

Install SDL2:

| Distro | Command |
|--------|---------|
| Ubuntu / Debian | `sudo apt install libsdl2-dev` |
| Arch Linux | `sudo pacman -S sdl2` |
| Fedora | `sudo dnf install SDL2-devel` |
| macOS | `brew install sdl2` |

### Build & Run

```bash
cd simulator
mkdir -p build && cd build
cmake ..
make -j$(nproc)
./simulator
```

### What you see

- **Home page**: live-updating clock, date, weather info, and a "Settings" button
- **Settings page**: WiFi / Display / About menu items, and a "Back" button to return

Click the Settings button to navigate; click Back to return. Mouse input is handled by SDL.

### Architecture

```
simulator/main.c        → SDL init, mock data thread (time/weather events)
                        → Uses page_manager + app_pages unmodified
components/page_manager/       → Page manager with ESP/PC platform abstraction
components/app_pages/        → Home & Settings page implementations
managed_components/lvgl__lvgl/ → LVGL v9.4 with built-in SDL driver
```

The simulator compiles the same C source files used on the ESP32 target.
When `ESP_PLATFORM` is not defined, `page_manager.c` uses pthreads instead of FreeRTOS.
