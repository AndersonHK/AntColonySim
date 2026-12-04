# Engine architecture

A `QuickGame` owns the session, the yard campaign and its live patches. Full Game keeps 192 patches, and the other modes run one. Each patch owns its surface, nests, colony simulation and local random streams. The desktop submits typed player actions. Starting brood changes the founder and worker state and returns an event the desktop can present. [Session](../native/QuickGame.h) · [Colony](../foundation/ColonySimulation.h)

## Simulation and save state

The session advances in fixed steps. Yard weather and actors advance once, then each patch applies its environmental effects and advances its local simulation. A persistent worker pool runs the independent patch jobs. After the barrier, the yard resolves competing founders in destination, source and departure order and publishes live populations. A departure records the breeder's identity, reserve and carried food. An admitted founder begins its local turn on the next tick. A rejected founder keeps its identity and nourishment in its source reserve for another attempt. [Turn boundary](../native/QuickGame.cpp) · [Worker pool](../foundation/PatchExecutor.h) · [Settlement](../foundation/Scenario.cpp)

Native snapshots store every patch at the tick boundary, including local terrain, actors, random streams and source flight reserves. The DOS adapter retains the active patch, uses the remaining seeds and population totals to construct offscreen patches, and preserves unused DOS bytes on export. [Native save format](native-snapshot.md) · [DOS save codec](../foundation/DosSimSave.cpp)

## Presentation and platforms

The local view owns camera transforms. The scene builder selects typed sprite instances and the renderer composites them. The Vulkan host consumes snapshots and uses a depth-tested pass on supported devices. Audio receives timed events independently of frame presentation; headless checks use an offline sink. [Graphics](graphics.md) · [Audio](audio.md)

Platform adapters own windows, filesystem operations, per-user directories and audio endpoints. The importer reads the supported DOS edition into local data files. Engine code consumes typed terrain, room and edition profiles. The project-owned application icon is separate from the game's original title art, which is read from the player's files. [Data and formats](resources.md) · [Portable build](build-portability.md)
