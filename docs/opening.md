# Scenario chooser and game desktop

On Windows, setup opens before the title if the game data needs preparation. Select **Choose original DOS folder and import** to prepare data. If you already have complete data, select **Use an existing prepared folder**. The game remembers the selected folder for the next launch. [Data requirements](resources.md#local-edition-profile)

Click the Maxis logo to advance immediately, or wait about four seconds for the title art from the installed SimAnt archives. Click the title outside the menu strip, press Enter, or let its timer elapse to open Select a Game. Enter or Q starts Quick Game. The host window is titled **AntColonySim**. The logo, title, and chooser use the original 640 × 480 layout. During play, the desktop adapts to the available window area.

**File → About** opens the same panel from the chooser and during play. The credits scroll inside the panel, while the build configuration and executable fingerprint stay in the footer. Press Enter or Esc, or use the close box, to return. [Desktop checks](../tests/DesktopCheck.cpp)

The File, Window, View, Options and Speed menus open on the title, chooser and game desktop. Commands that require an active colony are disabled at startup. F10 or Alt plus a heading’s initial opens a menu. Use the arrow keys and Enter, or press a heading, drag to a row and release. Escape closes the open menu. **Options → Master Volume** and F8 open the sound level control at every stage after the logo. Changes carry across the title, chooser and game.

The labels, dropdown entries, default window geometry, art, hotspots and fonts come from the external game archives. The desktop brings a clicked window to the front. Drag the title to move a window. Archive flags enable the left close box, the page-shaped lower control on the right, and the corner resize grip on their respective panels. Lowering moves a window behind other panels while keeping it open. Native dialogs close from the right. Modal dialogs keep input until dismissed. Reopen panels from Window. The local view's rightmost control maximizes and restores it inside the game desktop independently of Windows maximization. [Window controls and hit geometry](../native/WindowStack.cpp) · [Desktop checks](../tests/DesktopCheck.cpp)

| Control | Behavior |
| --- | --- |
| Local view | Walk, dig, pick up and deposit food. Click the grass-line mouth or a surface hole to change planes, or press Tab and give an order on the other side. Backspace centers on the yellow ant. |
| Map and mini map | Inspect terrain and occupants, select a plane or scent map, and click a location to center the local view. Press M to open or bring forward the mini map. Press M again to close it. The Map button on the Edit sidebar also opens it. |
| Yard | Switch between outdoor, indoor, colony, and population views. In Full Game, use Mate and Place to expand, then select an established patch to transfer. The DOS options record the selected view. [Yard panel](../native/YardPanel.h) |
| Behavior and Caste | Drag the triangular control or select a preset to change black work assignments or hatchling mix. The Caste menu item opens the **Black Caste** panel. Population shows the current counts for both colonies. |
| History and Status | Inspect live population, food, health and colony performance. History supports up to four selected series. Status identifies the scenario and adds yard percentages in Full Game. Click its continue prompt to close it. [Colony Status panel](../native/ColonyStatusPanel.h) |
| Info | Browse topics through the illustrated controls. Use the wheel over the card or Up, Down, Page Up and Page Down when the panel is in front to reach overflowing text. Card navigation stays in place while text scrolls. |
| Speed | Pause or choose Slow, Normal, Fast or Ultra. Space toggles pause. |
| Options | Set master volume, enable or disable effects/ambience and music separately, and control camera tracking and messages. |

**File → Save / Save As / Load** reads and writes the original DOS `.ANT` state file. The 307 fixed records store the terrain, live ant and brood lists, food, player, yard, and game clock. Loading decodes the current position and rebuilds occupancy and pathfinding from it. The DOS file omits the internal random-generator streams and several transient native details, so future simulation steps can diverge after loading. [DOS save codec](../foundation/DosSimSave.cpp) · [Compatibility checks](../tests/DosSimSaveCheck.cpp)

The yellow ant and both resident queens use 256 internal nourishment units per displayed health point. Saving rounds their reserves to the nearest whole point, with a minimum of one for a living ant with a positive reserve. Loading expands each stored point back to 256 units. DOS has no individual hunger field for ordinary adults, so their personal reserves and starvation timers restart when a save is opened.

The native tutorial opens at the next supported checkpoint and retains the imported DOS lesson number until you advance. An unmapped editor selector opens with the native Food tool and keeps its original DOS value until you choose a different tool. The DOS format uses the same selector for some native tools, including the individual scent tools. [Session save checks](../tests/ScenarioCheck.cpp)

The DOS file picker uses `.ANT`. The native picker also accepts identical DOS bytes named `.SIM`. The native game no longer reads or writes command-journal saves. [Scenario controls](modes.md)

Edit opens maximized below the menu bar when you start or load a game. A save with Yard in front opens Yard above Edit. Full Game opens Map, Behavior and Caste behind Edit. Restore Edit with its top-right control to reveal the panels behind it, or bring them forward from the Window menu. Click or press a key to dismiss a panel’s contextual help. The Map and Mini Map use the same coordinate transform for terrain, the camera outline and clicks. Underground cells are square, centered with noninteractive side margins. Terrain and life colors use the VGA map tables imported from your installation. Click the spider icon in the local tool strip to center on the surface spider.

**Auto Track** starts off and follows the preference stored in a loaded DOS save. When the yellow ant moves near a visible Edit edge, the camera scrolls just enough to keep up to two tiles ahead. Narrow views and map boundaries can shorten that lead. When the ant is offscreen or moving in another plane, remote orders leave the panned view in place. An entrance crossing follows the ant when you can see it enter or leave. Backspace and the yellow-ant button center on the ant immediately. A double-click keeps the world tile and plane selected by its first press, even if the camera moves between presses. [Camera and input checks](../tests/PlayerInputCheck.cpp)

Single-click a friendly adult to approach and request food. Double-click a friendly ant to request food. Use G or the Offer Food command to give food. While carrying food, click either segment of the black resident queen to approach and feed her. The yellow ant keeps the ration if the queen's reserve is above 90. A hungry yellow ant can also be fed on contact by a carrier. Clicking an enemy targets it for combat. A yellow soldier can attack either segment of the red resident queen. The Tools panel and the F, G and A keys provide the same orders for the nearest suitable ant. Ordinary play leaves the message ribbon clear.


Archive frames use the installed window flags and 15 × 15 control pictures. In its restored state, Edit can be moved by its title or resized from the bottom-right grip. The restored layout grows with the desktop until you move or resize it yourself. A larger view shows more of the map at the same tile size. Its picture and hit region share the same bounds. The frame border in the supplied window data is two logical pixels wide. [Window geometry checks](../tests/WindowStackCheck.cpp)

When the yellow ant eats a piece from a pile its health refills. The next piece can immediately be carried back to the nest. Walking while carrying a piece leaves a black food trail. **Tools → Lay alarm trail** leaves alarm scent on surface steps. Use the left **Scent** menu to inspect alarm, home or food scent in the local window. [Food and movement test](../tests/PlayerInputCheck.cpp)


## Recover a session

Open **File → Load** and select a game from the **Saves** folder. New saves go to `%LOCALAPPDATA%\AntColonySim\Saves`. The loader can also open saves from the earlier `Sim Ant\Saves` folder. An explicit `--settings-dir` puts **Saves** under that directory. The picker starts there for a new session and also offers it as a location when continuing a manually named game.

| File | Recovery point |
| --- | --- |
| `Autosave.ant` | Most recent successful checkpoint |
| `Autosave.old.ant` | One checkpoint earlier |
| `Autosave.older.ant` | Two checkpoints earlier |

The host takes an immutable snapshot of the running session every two elapsed minutes and writes it in the background. Identical paused sessions keep the existing history. Loading or starting a game restarts the timer. Recovery uses the same direct state loader as a manually saved game. Use **Save As** to keep a particular autosave under a permanent name. On the next recovery or save, the store completes an interrupted rotation from its staged DOS-format files. [Autosave storage](../foundation/Autosave.cpp) · [Rotation and recovery tests](../tests/AutosaveCheck.cpp)
