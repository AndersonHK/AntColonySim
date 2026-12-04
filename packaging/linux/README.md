# AntColonySim for Ubuntu 24.04 LTS

Install the amd64 package with APT from the folder where you downloaded it.

```sh
sudo apt install ./antcolonysim_0.2.0_amd64.deb
```

Open **AntColonySim** from the application menu. On first launch, select the folder containing your own English DOS VGA `SIMANT.EXE` and its archives. The importer prepares the data in your Linux user profile and leaves the original installation in place. You can also import from a terminal. Replace the example source with your own installation folder.

```sh
antcolonysim-import "/path/to/SimAnt-DOS" "${XDG_DATA_HOME:-$HOME/.local/share}/AntColonySim/data"
antcolonysim
```

The game requires a Wayland or X11 desktop and a hardware Vulkan driver for your GPU. The package includes SDL 3.4.22 statically and uses Ubuntu's OpenSSL and desktop libraries. The original game data and player saves are stored outside the package.

## Build the package

Run the following from the source checkout on Ubuntu 24.04 LTS (amd64). The build script downloads and SHA-256 verifies the [upstream SDL3 release](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22), checks the SDL desktop and audio backends, compiles both programs, runs the headless suite and assembles the `.deb` from CMake's installation output. Use `ANTCOLONYSIM_TEST_DATA=/path/to/prepared/data` to include the original-data tests. For Linux build dependencies, install:

```sh
sudo apt install build-essential cmake ninja-build binutils dpkg-dev curl python3 \
  glslc libvulkan-dev libssl-dev pkg-config libx11-dev libxext-dev libxrandr-dev \
  libxcursor-dev libxi-dev libxfixes-dev libxss-dev libwayland-dev libxkbcommon-dev libegl-dev \
  wayland-protocols libdecor-0-dev libasound2-dev libpulse-dev libdbus-1-dev
bash packaging/linux/build-deb.sh dist
```

[Project issues](https://github.com/AndersonHK/AntColonySim/issues)
