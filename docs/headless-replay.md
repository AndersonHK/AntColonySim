# Headless desktop replay

`AntColonySimCheck --replay` runs a recorded sequence of logical desktop inputs against the opening scenes and live game. It uses the game's indexed desktop layers and composites them in memory for frame assertions. The audio pipeline mixes PCM on an explicit 48 kHz clock with the offline sink. Replay opens no windows or audio devices and uses no hardware presentation. The bundled scripts use the prepared English DOS data. The desktop script also tests playback using its sound archive. [Desktop script](../tests/desktop.replay) · [Full Game script](../tests/yard.replay)

```powershell
./build/x64/Release/AntColonySimCheck.exe --replay tests/desktop.replay '<prepared data directory>'
./build/x64/Release/AntColonySimCheck.exe --replay tests/yard.replay '<prepared data directory>'
./build/x64/Release/AntColonySimCheck.exe --replay tests/death.replay '<prepared data directory>'
```

For a CMake build, substitute the path to its check executable. Omit the prepared data directory to use the usual headless data lookup. A script runs from top to bottom. One instruction occupies each line, with space-separated arguments. `#` begins a comment. A failed command or assertion reports the file and line and exits with an error.

| Instruction | Behavior |
| --- | --- |
| `seed 0x3751` | Set the starting world seed while the logo is visible. The default is `0x3751`. |
| `workers 4` | Use four patch worker lanes for the next game start or load. The default is one. Zero uses the engine's automatic selection. |
| `click x y [button]` | Press and release at logical desktop coordinates. The default button is `primary`. `secondary`, `double`, and `alt` select the other desktop pointer actions. |
| `down x y [button]`, `move x y`, `up x y` | Record the individual phases of a pointer gesture. |
| `key Enter`, `key Tab`, `key A` | Send a named key, uppercase letter, or digit. The named keys also include `Escape`, `Space`, `Backspace`, the four arrows, and `F10`. |
| `menu W` | Open a menu through its keyboard mnemonic. Use pointer or keyboard input to choose a row. |
| `tick 125 [count]` | Advance by the given number of milliseconds per timer update. As in the live game, each timer update admits up to 250 ms of elapsed time for simulation scaling and offline mixing. |
| `choose checkpoint` | Supply a named in-memory slot to the next file dialog. Trigger Save As or Load through the desktop or chooser. Save reuses the selected slot after a successful save or load. |
| `fixture contested-yard campaign` | Prepare a seeded DOS import in the named slot. The home colony has queens in reserve and nearby red colonies for placement tests. Use `choose campaign` and the chooser or desktop Load button to open it. |
| `watch 10 9` | Select a Full Game patch for `patch-turns`, `patch-player`, `patch-black-queen`, `patch-black-eggs`, `patch-black-hatched`, `patch-black-adults`, and `patch-red-queen`. The adults field counts the resident queen and colony-controlled adults. |
| `remember before frame` | Capture a field's current value under the name `before`. |
| `expect frame != $before`, `expect turns >= 1` | Compare a field against a remembered or literal value. Operators are `==`, `!=`, `>=`, and `>`. |
| `print player` | Print the current value of a field. |

`scene`, `mode`, `view`, `player-plane`, `player`, `entrance`, `turns`, `actions`, and `event` report game and desktop state. `frame` hashes the current in-memory image. `state` hashes a native game snapshot. `session` includes the desktop settings and timer remainder in the snapshot hash. `speed`, `sound`, `music`, and `volume` expose the effects of the corresponding controls. `music-clips`, `effect-clips`, `ambient-clips`, `dig-starts`, `effect-volume`, `audio-samples`, `mixed-frames`, and `device-opens` report offline audio evidence.

In Full Game, `yard-patch` reports where the player is controlling the ant, and `yard-mode` reports which Yard view is in front, with `-1` for another frontmost panel. `queen-reserve` reports the current patch's stored black queens. The Full Game script checks that transfer waits for an available body, hatches an egg, and moves player control between patches. It compares simulation state after rendering the Strategic Yard or the local Edit view with one patch worker lane. It then repeats the Strategic Yard continuation with four lanes and compares the frame and native session. All three continuations control the same patch and advance by the same recorded time.

The [death replay](../tests/death.replay) uses a starving surface worker and a replacement egg underground. It follows the camera and compares frames through the struggle, the death card, its dismissal, and the hatch.

Record the exact input coordinates and timer intervals for a regression. Compare a frame to one captured earlier in the same script when a popup or panel is expected to change it. To exercise continuation, capture a state, save with a desktop command, advance the game, and replay the same interval after loading the slot.
