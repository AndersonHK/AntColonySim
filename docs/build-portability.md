# Building on Windows, macOS, and Linux

The CMake build separates the simulation and scene library, platform hosts, and headless checks. Interactive hosts require complete data prepared from the original DOS installation. Run `antcolonysim-import`, then pass its destination with `--data`. The Windows Visual Studio 2022 solution is also a native build entry point. [CMake targets](../CMakeLists.txt) · [Data format and import](resources.md)

## Dependencies and configure commands

| Target | Build dependencies | Output |
| --- | --- | --- |
| Windows native host | VS2022 x64 v143, Windows SDK, Vulkan SDK with `glslc`, and Python 3 | `AntColonySim.exe` |
| macOS host | Xcode C++20 toolchain, SDL 3.2 or later, and Vulkan SDK with `glslc` | `AntColonySim.app` |
| Linux host | C++20 toolchain, SDL 3.2 or later, Vulkan SDK with `glslc`, and OpenSSL development libraries for the importer | `antcolonysim` |
| Headless checks | C++20 and the platform's standard runtime | `AntColonySimCheck` |

On Windows, use the Visual Studio generator for a native solution and Release build.

```powershell
cmake -S . -B build/cmake -G 'Visual Studio 17 2022' -A x64
cmake --build build/cmake --config Release
```

Add `-DANTCOLONYSIM_USE_SDL_HOST=ON` for the alternate Windows SDL host. Its build and install outputs include the SDL DLL when the available SDL package provides a shared library.

Both Windows hosts use Python 3 to generate `antcolonysim.ico` in the build tree and embed its frames as an executable resource. The application window uses the same artwork. Headless CMake builds skip icon generation. [Icon provenance](source-release-review.md#application-icon)

On macOS and Linux, point `CMAKE_PREFIX_PATH` or `SDL3_DIR` to the system or separately managed SDL3 package if CMake cannot find it automatically. The source configuration does not download dependencies.

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --parallel
```

## Local checks before committing

Run these checks from the repository root on the development machine. The headless build uses synthetic fixtures and opens no audio device. On Windows, use the VS 2022 x64 toolchain and add `-G "Visual Studio 17 2022" -A x64` to the configure command. Use the same checks on a local Linux or macOS host when validating that platform.

```sh
cmake -S . -B build/check -DCMAKE_BUILD_TYPE=Release -DANTCOLONYSIM_BUILD_HOST=OFF -DANTCOLONYSIM_BUILD_IMPORTER=OFF -DBUILD_TESTING=ON
cmake --build build/check --config Release --target AntColonySimCheck
ctest --test-dir build/check -C Release --no-tests=error --output-on-failure
python -B -m unittest discover -s tests -p "test_*.py"
```

Use `py -3` or `python3` if that is your local Python launcher. For a change that affects gameplay or imported data, add `-DANTCOLONYSIM_TEST_DATA:PATH="<prepared data directory>"` when configuring. The same CTest command then runs the external-data suite as well.

The external-data suite and [desktop replay](headless-replay.md) run without creating a native window. On Windows, use `AntColonySimCheck --window-presentation` separately to exercise native window placement and fullscreen transitions with hidden windows.

## Host boundaries

Windows uses Win32 input and window placement, Vulkan presentation, XAudio2, and native file dialogs. The macOS and Linux host uses SDL3 windowing, asynchronously selected native save paths and SDL3 audio streams. On Linux the file picker depends on the desktop environment. Use `--load <file>` to open an `.antx`, `.ANT` or `.SIM` file directly in the SDL host. `--offline-audio` uses the device-free backend. The host can run with no sound archive. Alt+Enter toggles borderless fullscreen in the SDL host. [SDL dialog behavior](https://wiki.libsdl.org/SDL3/SDL_ShowOpenFileDialog) · [SDL host source](../platform/sdl/Main.cpp)

The SDL host creates a Vulkan window and uses the same indexed and depth shaders as Win32. Interactive builds require Vulkan headers and `glslc`, and interactive runs require a compatible hardware GPU and Vulkan driver. On macOS, install a Vulkan loader and a portability driver such as MoltenVK. Existing launch scripts can still pass `--renderer vulkan`. The headless build does not need a GPU. [Shared presenter](../native/VulkanPresenter.cpp) · [SDL Vulkan surface](../platform/sdl/VulkanSurface.cpp)

The shared save codec and rotation logic call private Windows or POSIX filesystem adapters. Both reject nonregular save destinations and stage files before atomic publication. Autosave locks are Windows exclusive handles or POSIX advisory locks. Linux stores per-user data under `$XDG_DATA_HOME/AntColonySim` or `~/.local/share/AntColonySim`, and macOS uses `~/Library/Application Support/AntColonySim`. Keep prepared assets in the `data` child and autosaves in `Saves`. [Storage adapters](../platform/SaveFiles.h)

## Verification

Windows x64 Release was built with Visual Studio 2022 through CMake. Both the asset-free CTest and the external-data regression passed. The alternate SDL host presented indexed frames through the shared Vulkan path. Checks ran hidden and with audio offline.

The 0.2.0 Ubuntu 24.04 LTS amd64 package passed all six headless tests on WSL. APT resolved its dependencies, and the package was unpacked, configured and purged in isolation. Its importer reproduced the Windows prepared data from the same DOS installation. Live Vulkan presentation and physical audio output on Linux still need desktop testing. [Ubuntu packaging and build instructions](../packaging/linux/README.md)
