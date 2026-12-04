# Surface terrain and traversal

[SurfaceWorld](../foundation/SurfaceWorld.cpp) generates the first yard patch as a 128 × 64 terrain grid indexed by `[x][y]`. [GameRandom](../foundation/GameRandom.h) owns the seed and advances the same 16-bit shift register as the DOS `SRand` family. Each advance shifts left and XORs `0x1bf5` when the outgoing high bit is set. Ranged draws take the unsigned remainder of the new word.

The `--seed` option selects the initial patch seed. The active save carries its patch seed, so tests can replay a patch independently of startup timing. [Patch seed generation](../foundation/PatchSeeds.cpp) · [Seed checks](../tests/PatchSeedsCheck.cpp)

On Win32, entering the intro converts elapsed host time into a 16-bit BIOS-style tick and warms a private CRT-compatible stream once. If a new game starts before that initialization, the same conversion happens on demand. Each unseeded new yard consumes the next 192 entries in storage order, including after a return to the chooser. Loading a save uses its stored yard table. An explicit `--seed` selects the same starting patch and yard on each new game in that process. SDL seeds an unseeded game when that game starts. [Yard seed sequence](../foundation/PatchSeeds.cpp) · [Seed checks](../tests/PatchSeedsCheck.cpp)

The yard builder lays grass and rock layers, places ant-lion pits, initializes sow bugs, and scatters decorations. Rock and decoration layers share a stamp operation that checks each occupied cell before writing the footprint. The local pack supplies rock shapes, pit rim tiles and sow bug tiles. Rock placement samples Y before X, pit centers draw ranges `0x41`, `0x40`, `0x21`, and `0x20` in order, and decoration variants draw only after their footprint fits. Fixed draw order gives the same terrain and terminal RNG word from the same patch seed. [Yard builder](../foundation/SurfaceGeneration.cpp) · [Local table reader](../foundation/LocalTables.cpp)

`InitSow` places bugs in slots 2 and 1. `DoSow` reads slots 0 through 2, so the fresh slot at the origin can turn, change its tile, and eventually move. Each bug checks its destination before restoring the origin and placing its new pose. A blocked turn updates the pose in place.

Between hunts the spider uses the high three bits of its next random word to pick a heading, then checks nearby directions for passable ground. The low bits of successive shift-register draws are correlated. Using them for both the decision to wander and the heading omitted four starting directions and concentrated the walk in the lower-right corner. The regression checks all eight headings on open ground and travel from all four patch corners. [Predator movement](../foundation/Predator.cpp) · [Predator checks](../tests/PredatorCheck.cpp)

Surface holes link a surface row to the same column underground. In each colony's surface half, the expected hole position moves from left to right with the nest column. A Full Game founder's actual surface hole sets the starting position for nearby exits. The surface stores each colony's exit lookup and the most recently placed column. Traversal follows the stored pair and avoids occupied landings. The food patch uses one-to-four-piece tile stacks. Picking up the last piece draws replacement grass from the yard RNG. [Player and nest commands](nest.md)

The surface revision signals route caches after a ground mutation by a yard creature or a newly stamped entrance. A viewport resize reclamps both the active and inactive camera footprints. Views that observe a different colony keep their own center while the ant moves. [`MapProjection`](../foundation/MapProjection.h) gives painting and hit testing a common set of half-open cell edges, including bounds that do not divide evenly by the grid size. [Geometry and invalidation checks](../tests/MapCheck.cpp)

An entrance search projects the new column between neighboring mouths and the edges of its colony's half. The closest usable surface cell in that range gets the hole. It needs an open center and a nearby landing. The rim can replace empty ground and surface decorations. Rocks, food, animals, pits and placed barriers survive the search. If the search finds no site in range, the underground floor can still be dug and the grass stays intact. Repeating placement for a linked column keeps its surface hole, terrain revision and RNG state. DOS-format saves retain their original mouth coordinates, including older entrances laid out in a different order. [Entrance placement](../foundation/SurfaceWorld.cpp) · [Traversal checks](../tests/TraversalCheck.cpp)

## House rooms and entrances

The two DOS ground-art banks contain different images at the same tile indices. Local surface and nest views use the bank for the active patch. On the 12 × 16 yard grid, the first 38 patch numbers in column order select indoor layouts. The room depends on position. The kitchen at (0,0) has a double sink. Other rooms include checker floors, carpet along either wall, outlets, and patches with table legs, a penny or a paper clip. The yard generator scatters rocks and vegetation for the remaining patch numbers. [Room builder](../foundation/HousePatch.cpp) · [Room catalog](../foundation/RoomScenes.cpp)

Indoor holes and food piles use floor-specific tiles. Picking up the last ration exposes the floor underneath. An indoor save stores the house bank selector and the active map. Loading infers the room’s food-drop direction from its yard coordinates. The nest cutaway uses house artwork for its top edge, walls and tunnels. Original artwork for some underground tiles still resembles soil. [Surface checks](../tests/SurfaceCheck.cpp) · [Rendered room and traversal checks](../tests/ScenarioDesktopCheck.cpp)

## Deterministic evidence

The English DOS executable supplied a reference for transfers into the occupied yard patch at (10,8) and the kitchen at (0,0). Each destination had seed 14161 and strategic populations of 48 black and 32 red. The current transfer check compares terrain below the grass rows, adult census, food stock and player caste to that reference. It checks mouth order and pairing on both terrain banks and verifies that the generated maps survive a save and reload. [Transfer comparison](../tests/ScenarioCheck.cpp)

[SurfaceCheck](../tests/SurfaceCheck.cpp) checks all 8,192 terrain bytes by FNV-1a and checks the RNG word after yard generation and after 1, 2, 4, and 8 consecutive sow updates. Its two seeded fixtures start with empty surface life grids and fresh sow slots. Seed `0x3751` also drives the headless opening check. Seed `0x59e9` exercises an initially empty sow slot by update 8.

In an earlier DOSBox comparison, the native builder matched all terrain bytes and the RNG word at the same five checkpoints for ten seeds. The original English DOS VGA test used the yard bank, empty surface life grids, and fresh sow slots.

The native starting-ant sampler uses a caste lookup and a separate collision retry budget for each colony. The food sampler groups projected drops by cell before filling each pile to its capacity. An earlier comparison with the prior native implementation matched terrain and life grids, food stock, terrain revision, and RNG at 1,280 checkpoints across 64 seeds, five layouts and three sine tables. The fixtures included imported terrain and occupied cells.

| Seed | Terrain hash after patch | RNG word after patch | Terrain hash after 8 updates | RNG word after 8 updates |
| --- | --- | --- | --- | --- |
| `0x3751` | `a6496e0551bcb604` | `0xdbfb` | `9973a0a946f035c0` | `0x9b62` |
| `0x59e9` | `9377d145957dfad0` | `0x1ba2` | `ee8b855a46504719` | `0x93c9` |

A read-only reference run checked the fixed-range `SRand1` call sites and read the rock and sow tables from the verified DOS executable. It derived the fixture hashes and sow slots without starting the game, using the pinned reconstruction and the observed DOS evaluation order. [Terrain regression](../tests/SurfaceCheck.cpp)

These checks cover the fresh yard constructor and isolated sow updates with equal seeds and empty life maps. A complete `RandWorld` comparison would also require the other world arrays, nest generation, starting life and food, and the scheduled simulation calls that consume random draws between sow updates.


Automatic Quick Game worlds now select patch (11,8) from a 192-entry table produced by the Microsoft-style CRT random sequence. The startup clock and warm-up seed that stream. Explicit `--seed` inputs and the DOS patch-seed table retain the selected patch seed directly. Terrain identity for a fixed patch and the host timing of selection are separate claims. [Seed selection](../foundation/PatchSeeds.cpp)

Map and Mini Map use the same square cell projection for painting and picking. The surface overview uses `CTab` in the yard and `HTab` indoors, with `LTab` for occupants. Both terrains share the underground `CTabR` colors. Headless checks sample the two surface palettes and the common underground palette, including a house tile beyond the yard table's range. [Map projection](../foundation/MapProjection.h) · [Map checks](../tests/MapCheck.cpp)
