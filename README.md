# AntColonySim

AntColonySim is an unofficial native C++20 fan remake of **SimAnt**, the 1991 game by Maxis. You play an individual ant while directing a colony competing for food, defending its nest, and expanding across a yard. The engine reads graphics, sound, layouts, and edition-specific data from your own English DOS VGA installation. It supports DOS saves, Vulkan rendering, and a headless simulation.

The original game provides a playable baseline. Our aim is to keep the engine native, modernize it, and expand the simulation over time. The current build supports Quick Game, Full Game, Experimental, and Tutorial. New species and expanded game modes are future work. [Gameplay roadmap](docs/roadmap.md)

**[Download the Windows or Linux playtest](#download-and-install)**

![Widescreen Full Game showing black and red ants foraging around nest entrances, rocks and caterpillars](docs/screenshots/full-game-yard.png)

*Full Game on a 3840 × 2160 display, using artwork from the player's DOS installation. This project is not endorsed by or affiliated with EA or its licensors.*

## Native features

- **192 live yard patches, simulated in parallel.** Every patch in Full Game has its own surface and nests. Foragers keep hauling food, queens lay eggs, and rival colonies fight while you play elsewhere. A pool of worker threads advances every patch on the same clock. [Campaign simulation](docs/modes.md)

  In a late-game save with 4,576 adult ants and all 192 patches contested, an Intel Core i9-13900K sustained **47.99 of Ultra’s 48 ticks per second** with 32 workers. One worker managed 12.46 ticks per second on the same save. Both runs reached identical simulation state after 1,000 ticks. The paced benchmark included desktop frame preparation and offline audio, with GPU presentation and autosave excluded. [Benchmark results](docs/benchmarking.md)

  ![Strategic Yard population graph showing black and red colonies present in all 192 patches](docs/screenshots/strategic-yard.png)

- **High-resolution and widescreen play.** Expand the Edit window to see more of the yard or nest. The original pixel art keeps its proportions. Alt+Enter switches between windowed and fullscreen play. [Display and rendering](docs/graphics.md)
- **Display scaling.** The interface follows the monitor's scale by default. Choose **Options → Display Scale** to set it manually from 75% to 400%. On a fresh install the window opens at the DOS resolution of 640 × 480 multiplied by that scale.
- **Volume control.** Open **Options → Master Volume** or press **F8** to adjust the saved volume. Music and sound effects also have independent on/off switches. [Controls](docs/opening.md)
- **Colony management.** In the Full Game Yard, press **AUTO MATE** beneath **Queens** to recruit black breeders automatically. **Automatic** and **Manual** control queen placement separately, so you can automate flights and still choose each new colony's site. [Mating and settlement](docs/breeding-and-spawning.md)
- **Food and brood care.** Foragers bring food home, workers carry rations to a hungry queen, and well-fed nestmates can share with a starving ant on contact. Nurses move crowded brood into reachable dry nursery space. [Colony simulation](docs/colony.md)
- **Raids and expansion.** Black soldiers that discover a scented red entrance can take the fight underground. Red can send a male and new queen out to establish a neighboring colony. [Campaign and breeding](docs/breeding-and-spawning.md)
- **Full-yard saves.** A versioned `.antx` save preserves the tunnels, ants, food and brood in every patch. File → Load opens `.antx` saves and imports DOS `.ANT` and `.SIM` games. Three rotating checkpoints support recovery. [Save compatibility](docs/opening.md#recover-a-session)

## Related project

If close reproduction of the DOS game is your priority, **OpenSimAnt** is another fan project. Its C# simulation and Godot frontend explicitly target a faithful 1:1 remake, and its developers compare recorded simulation runs against the original. [OpenSimAnt project and verification approach](https://github.com/Jrbesse/OpenSimAnt#readme)

AntColonySim is independent of OpenSimAnt, Maxis and Electronic Arts. The MIT license covers the original project contributions under the maintainer's control. Original game material stays with the player. [License](LICENSE) · [Notices](NOTICE.md) · [Source and distribution review](docs/source-release-review.md)

## Download and install

AntColonySim 0.2.0 requires your own English DOS VGA copy of SimAnt and a Vulkan-capable graphics driver.

| Edition | Download | Setup |
| --- | --- | --- |
| Windows x64 installer | **[Download MSI](https://github.com/AndersonHK/AntColonySim/releases/download/v0.2.0/antcolonysim-0.2.0-windows-x64-playtest.msi)** | Run Setup, select the folder containing the original DOS `SIMANT.EXE`, then launch **AntColonySim** from the Start menu. |
| Windows x64 portable | **[Download ZIP](https://github.com/AndersonHK/AntColonySim/releases/download/v0.2.0/antcolonysim-0.2.0-windows-x64-playtest.zip)** | Extract to a writable folder, open **AntColonySim.exe**, and select your DOS installation when prompted. |
| Ubuntu 24.04 LTS (amd64) | **[Download DEB](https://github.com/AndersonHK/AntColonySim/releases/download/v0.2.0/antcolonysim_0.2.0_amd64.deb)** | From the download folder, run `sudo apt install ./antcolonysim_0.2.0_amd64.deb`. Open **AntColonySim** from the applications menu and select your DOS installation. |

For Linux setup from a terminal, replace `/path/to/SimAnt` with the folder containing your DOS installation.

```sh
antcolonysim-import "/path/to/SimAnt" "${XDG_DATA_HOME:-$HOME/.local/share}/AntColonySim/data"
antcolonysim
```

[All 0.2.0 release files](https://github.com/AndersonHK/AntColonySim/releases/tag/v0.2.0) · [SHA-256 checksums](https://github.com/AndersonHK/AntColonySim/releases/download/v0.2.0/SHA256SUMS.txt)

Each download includes the engine and importer. The importer reads your original DOS files and prepares a local copy of the data for the engine. If you are upgrading and Setup reports that your prepared data is out of date, run the new importer against the same source and destination. [Windows setup details](packaging/windows/README.txt) · [Data requirements](docs/resources.md#local-edition-profile)

Saves and options live under `%LOCALAPPDATA%\AntColonySim` on Windows and `$XDG_DATA_HOME/AntColonySim` on Linux (normally `~/.local/share/AntColonySim`). **File → Load** opens manual saves and the three rotating automatic checkpoints. To select a custom prepared data folder, use `--data <directory>` or `ANTCOLONYSIM_DATA`. [Save compatibility](docs/opening.md#recover-a-session)

## Build and test

Open **AntColonySim.sln** in Visual Studio 2022 with the v143 C++ desktop toolset, Windows SDK and Vulkan SDK. Install Python 3 with the Windows launcher available as `py -3` so the build can stage the icon. The solution builds the engine, the importer and the headless regression executable. PowerShell 7 can run the same build. Replace the example input with your installed DOS folder.

```powershell
.\tools\build.ps1 -Configuration Release
if ($LASTEXITCODE -ne 0) { throw 'Release build failed.' }
$bin = '.\build\x64\Release'
& "$bin\antcolonysim-import.exe" 'C:\Games\SimAnt-DOS' "$bin\data" | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Game data import failed.' }
& "$bin\AntColonySimCheck.exe" "$bin\data"
if ($LASTEXITCODE -ne 0) { throw 'Regression suite failed.' }
& "$bin\AntColonySim.exe"
```

CMake also exposes the common C++ targets and platform hosts. Use `AntColonySimCheck --core-only` for the synthetic fixtures and supply a prepared directory for original-data parity checks. See the portability guide for build requirements and the status of each host. [Build configuration](CMakeLists.txt) · [Portability guide](docs/build-portability.md)

To assemble both local Windows packages, build Release and run `tools/package_playtest.ps1 -Original "<DOS installation>"` with PowerShell 7. It validates the prepared resources, builds the ZIP and MSI from the same payload, exercises a fresh ZIP installation silently and writes checksums in `build/packages`. Use a Windows Python installation that provides `msilib`. Full package qualification requires a DOS installation with both `SOUND.DAT` and `SOUND.NDX`. Players can run either edition without those sound files. [MSI details](docs/install-msi.md)

## Play

Select **Quick Game** for two established colonies or **Full Game** to found the black nest as a winged yellow queen. Alt+Enter switches presentation at the desktop resolution. **File → About** identifies the running build. [Controls](docs/opening.md) · [Campaign and breeding](docs/breeding-and-spawning.md)

## Project layout

| Location | Owns |
| --- | --- |
| `foundation/` | Simulation, campaign, local data decoding and DOS serialization |
| `native/` | Desktop UI, view and rendering, and the Windows host |
| `platform/` | System adapters and portable host entry points |
| `branding/` | Windows application artwork |
| `tests/`, `headless/` | Synthetic and original-data compatibility checks |
| `tools/`, `packaging/` | Data import, builds, ZIP/MSI assembly and review tools |
| `docs/` | Controls, simulation and rendering, build guides and source review |
| Ignored `build/`, `work/`, `data/` | Private builds, reference material and owner-supplied resources |

See the architecture guide for runtime ownership and the contribution guide for compatibility checks and asset provenance. [Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md)
