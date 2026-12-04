# Native snapshots

The full-yard game saves at the end of a simulation tick, after the patch jobs and their shared yard updates have finished. A snapshot has one yard section and 192 patch sections in row-major order. Quick, Tutorial and Experimental games have one patch section. Each patch section stores the surface, the two nests, and the local simulation. The yard section stores the active location, campaign progress, global random state, simulation clock, and player settings. Resuming with a different number of patch workers uses the same simulation state.

## Container schema 1

All multibyte integers are little-endian. Coordinates use signed 32-bit components. Booleans are one byte with values 0 and 1. Enums are one byte and are validated against the owning type. Fixed arrays use their schema-defined element count. Variable-length arrays and byte strings use a 32-bit length followed by their contents. The codec writes fields individually, so C++ struct layout and pointer size have no effect on the file.

| Header field | Bytes | Value |
| --- | --- | --- |
| Magic | 8 | `ACSNAP\r\n` |
| Schema version | 2 | `1` |
| Simulation rules version | 2 | `2` |
| Directory entry count | 4 | Yard section plus patch sections |
| Total file size | 4 | Header, directory and payloads |
| Directory CRC-32 | 4 | Standard CRC-32 over the directory bytes |

Each directory entry has a 16-bit section type, a 16-bit index, a 32-bit absolute file offset, a 32-bit payload length, and a 32-bit CRC-32 over that payload. The first entry has type 1 and index 0 for the yard. The remaining entries have type 2 and increasing patch indices. A full-yard patch index is `y * 12 + x`. A single-patch game uses index 0. Payloads follow the directory contiguously in entry order. At most 193 sections are allowed, each with a size of 1 byte through 2 MiB.

Open verifies format and rules versions, directory counts and integrity, and each payload extent and checksum before decoding simulation fields. Each section decoder consumes its whole extent. A failed load leaves the existing session available. The yard payload can also carry a bounded desktop-options field with its own version. It preserves the fractional millisecond carried between desktop timer updates, alongside the simulation clock's pending whole milliseconds.

Desktop options version 3 also records the world target and time remaining when a single click holds an egg carrier one tile short of arrival. A resumed session gives the second press the same remaining interval. Earlier desktop options release any held arrival on load so the carrier can finish its move.

Checkpoints taken during yellow's death or subsequent hatch use desktop options version 4. A saved death records the original body, tile and plane, cause, animation progress, and any pending change of camera. Loading resumes the presentation at the death site. Dismissing the death message releases the camera to the replacement ant when one is available.

## Compatibility

New snapshots use `.antx`. Earlier `.colony` snapshots use the same container and open through the native loader. Saving an opened `.colony` snapshot prompts for an `.antx` filename.

Keep schema and rules versions separate. Schema 1 loads both rules 1 and 2. Earlier 0.2 games retain their yard and resume under rules 2, including egg-first player transfer and the revised death handoff. The active site keeps player control. A healthy yellow body left in an offscreen patch becomes an autonomous black ant during load. Saving writes the current rules version. Future wire layouts need their own decoder or migration. The loader rejects unknown schemas and rules.

DOS import reconstructs the detailed active patch from its legacy records. For the other 191 Full Game patches, the importer generates terrain from each saved seed and layout and initializes each side to its recorded adult population, including the resident queen. Individual offscreen tunnel layouts, brood, pantries and random-stream positions were absent from the DOS file. Generation runs once at import with no historical catch-up. Normal saves, Save As and autosave write native snapshots. The compatibility codec can still project representable state for DOS checks. A DOS import retains the original extension bytes for that projection.

The save contains campaign data and the numerical profile values owned by the session. The installed data directory still supplies the prepared tables, graphics, sounds and other edition assets used by the running game.
