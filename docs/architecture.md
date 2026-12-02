# Engine architecture

A `QuickGame` owns the active session, the yard campaign and the detailed patch the player is visiting. The patch owns its surface, nest and colony simulation. The desktop submits typed player actions. For example, starting brood changes the founder and worker state in the session and returns an event the desktop can present. [Session](../native/QuickGame.h) · [Colony](../foundation/ColonySimulation.h)

## Simulation and save state

The session advances in fixed steps. The organism registry owns each registered creature and invokes its behavior in the appropriate turn phase. The bounded patch scheduler has a serial reference path and applies transfers at a tick boundary. The current campaign keeps the visited patch in detail and updates offscreen colonies through the strategic simulation. Fully simulated persistent offscreen nests are a roadmap item. [Organisms](../foundation/Organisms.h) · [Patch scheduler](../foundation/PatchScheduler.h) · [Roadmap](roadmap.md)

The DOS adapter retains the input save image and updates named, validated field views. It preserves unused bytes. A patch transfer restores the target seed and population and builds its local terrain; returning to an earlier patch can produce a different tunnel layout. [Save codec](../foundation/DosSimSave.cpp) · [Campaign](modes.md)

## Presentation and platforms

The local view owns camera transforms. The scene builder selects typed sprite instances and the renderer composites them. The Vulkan host consumes snapshots and uses a depth-tested pass on supported devices. Audio receives timed events independently of frame presentation; headless checks use an offline sink. [Graphics](graphics.md) · [Audio](audio.md)

Platform adapters own windows, filesystem operations, per-user directories and audio endpoints. The importer reads the supported DOS edition into local data files. Engine code consumes typed terrain, room and edition profiles. The project-owned application icon is separate from the game's original title art, which is read from the player's files. [Data and formats](resources.md) · [Portable build](build-portability.md)
