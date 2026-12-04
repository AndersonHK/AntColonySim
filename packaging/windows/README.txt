AntColonySim 0.1.7 — Windows x64 playtest

AntColonySim is an unofficial engine compatible with the English DOS VGA
edition of SimAnt. Supply an installed copy of the original game.
Windows 10 or later, x64. Requires a Vulkan-capable GPU and its graphics driver.

MSI
Run the installer for your Windows account. Select the DOS folder containing
SIMANT.EXE, HCEGANT.DAT, SHARED.DAT and FONT1 through FONT4. If the installation
has sound, keep the SOUND.DAT and SOUND.NDX pair together. Read the release
notes in Setup, then launch AntColonySim from the Start menu. Fresh installs
default to %LOCALAPPDATA%\Programs\AntColonySim.

Portable ZIP
Extract the entire ZIP into a writable directory. Double-click
antcolonysim-import.exe, choose your original DOS folder, and select Prepare.
The importer defaults to the data folder beside it. Change lets you select
another parent folder for data. When preparation finishes, open AntColonySim.exe.

You can also prepare data from PowerShell. Substitute your original DOS folder:

  .\antcolonysim-import.exe "C:\path to your DOS game" ".\data" | Out-Host
  .\AntColonySim.exe

The importer checks the supported edition, copies its runtime resources and
prepares the local simulation and presentation tables. Data stays on your
computer. The importer reads the original executable as data. Repeating the
import verifies the prepared files and adds the edition profile when absent.

Custom data and settings
The game requires complete prepared data before the title screen. When setup
opens, choose "Choose original DOS folder and import" or "Use an existing
prepared folder". The game remembers the selected folder. To choose a folder
for a particular launch, pass --data "<path>" or set ANTCOLONYSIM_DATA. The
command-line option takes precedence. SIMANT_DATA works as a legacy fallback.
New .antx saves default to %LOCALAPPDATA%\AntColonySim\Saves. File > Load
opens earlier .colony snapshots and imports English DOS .ANT/.SIM files,
including saves from the earlier Sim Ant profile. Saving an opened game
from an earlier format asks for a new .antx filename.
Use --settings-dir "<path>" for a separate profile during tests.

Upgrading or removing
An MSI upgrade reuses your registered install folder and DOS source. The
previous MSI removes its own files and shortcut during the transaction.
For a portable upgrade, extract a fresh folder and import your data again.
Remove the application with Windows Apps & Features, or delete the portable
folder. Setup leaves your original game, prepared data and saves in place.

See RELEASE-NOTES.txt for this build and NOTICES.txt for licensing.
