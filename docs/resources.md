# DOS archives and VGA graphics

[Resources](../foundation/Resources.h) reads the original DOS game data from a user-supplied directory. The VGA profile uses the required `SHARED` and `HCEGANT` archive pairs. Lookup follows DOS order across optional `LANGUAGE`, `SHARED`, `HCEGANT`, and optional `SOUND`. Each pair consists of an `.NDX` and a `.DAT`. A missing key returns an empty optional. An invalid archive or record reports a diagnostic. `FONT1` through `FONT4` are available as external font files. The local importer copies only each validated archive’s record area. It discards the 256-byte registration trailer and builds the required runtime tables from the supported DOS executable.

The index count delimits the 8-byte entries after a 20-byte header. Each entry contains a file-relative offset, signed ID, kind, and flags. Entries are sorted by kind and ID. The offset is relative to the end of the 14-byte data header. A 10-byte record header supplies the little-endian payload size. Bit 0 indicates compression. With bit 2 also set, recall prefixes the stored picture with the original `0xffff` marker and the picture reader decompresses it. The other compressed records carry a 16-bit unpacked size and are decompressed on recall. LZSS uses a 4096-byte ring, LSB-first flags, and 3–18-byte matches.

The shipped pictures decode to row-major palette indices. Each four-plane picture row contains one byte group per plane, with the most significant bit on the left. Type 3 rows place a coverage mask before the color planes. A set mask bit replaces the destination. Type 0 also supports the shipped 1-bit pictures, returned as values 0 and 1 for caller-selected colors. The 640 × 480 VGA setup programs palette 0, dropping the low two bits of each RGB component and expanding the DAC channels to eight bits for presentation.

| Startup resource | Lookup | Dimensions or role |
| --- | --- | --- |
| VGA splash | Bitmap `0x6d63` | 257 × 195 |
| Intro top | Bitmap `2000` | 512 × 172 |
| Intro bottom | Bitmap `2001` | 512 × 200 |
| Scenario | Window `2` | Layout and objects |
| Intro | Window `3` | Layout and objects |
| VGA palette | Palette `0` | 16 game colors |

## Local room scenes

The prepared directory includes `NATIVE-ROOMS.BIN` beside the typed native table pack. The room reader validates the signature, record counts, draw-command types, tile coordinates, and stamp footprints before publishing either pack to the engine. The compositor applies the selected scene's commands in their stored order. Wall and floor patterns share one grid painter, and outlet panels derive their dimensions from the supplied stamps. Seeded scatter consumes draws across each full layer, including cells covered by later trim or furniture. A loaded save can carry its own indoor terrain and uses the default drop direction if its yard position falls outside the generated scene catalog. [Room scene reader](../foundation/RoomScenes.cpp) · [Room renderer](../foundation/HousePatch.cpp) · [Synthetic parser checks](../tests/RoomScenesCheck.cpp)

A DOSBox check executed the original room drawing overlay and random generator from the verified English VGA executable. The harness supplied a seed and skipped the game's graphics and actor setup. All 8,192 terrain cells, the final random state and the drop direction matched the native compositor for each of 38 rooms at seeds 1, 14,161 and 65,535.

## Local edition profile

[Edition profile](../foundation/EditionProfile.h) loads `NATIVE-PROFILE.BIN` beside the private room and table packs. It carries local overlay placements and timing for the food-share, pit and spider scenes, Yard presentation and actor data, plus DOS scoring and raid parameters. Picture pixels come from the installed archives. Interactive play requires the complete edition profile. To upgrade an existing prepared directory, run the current importer with your original installation and the same destination. It verifies existing prepared files before adding the profile. [Importer](../tools/import_data.cpp) · [Composition checks](../tests/EventCompositionCheck.cpp)

The Yard actor profile supplies starting poses, walking strides, doorway exposure, mowing routes, and mower and sale-sign placement from the supported edition. It also drives local footsteps and mower damage. Complete data preparation adds the profile independently of any existing `.ANT` saves. [Yard actor profile](../foundation/YardActorData.h) · [Yard checks](../tests/YardLifeCheck.cpp)

## Animation frames

[EventAnimation](../native/EventAnimation.h) plays an ordered list of indexed pictures with caller-supplied frame durations. Frames can be supplied directly or loaded as bitmap records through `Resources::picture`, including compressed and masked pictures. The DOS archive inventory for this installation contains no records of kinds 12 or 13. This player uses the same picture decoder as the other native views.

The host starts or dismisses playback, passes elapsed time, and paints the underlying scene before compositing the current frame. The player centers the picture in the supplied framebuffer, clips it to the viewport and preserves the background wherever the frame's mask is clear. A single update can cross multiple frame boundaries. The playback mode determines whether the last frame ends the sequence or wraps to the first. [Synthetic frame checks](../tests/EventAnimationCheck.cpp)

## Card records

[InfoCard](../foundation/InfoCard.h) reads card layouts, optional titles and referenced text through the standard archive lookup. Card records start with height and width in big-endian words. Ordered `PICT` entries contain an image ID, rectangle and signed link targets with their own rectangles. `TEXT` entries contain a rectangle and an ordered list of text IDs. Rectangles are card-relative and half-open. Some shipped picture and text rectangles extend beyond the nominal canvas, so the reader preserves their coordinates for clipping by the caller. [Card format checks](../tests/InfoCardCheck.cpp)

The title reader decodes a NUL-terminated label and expands underscores to spaces. Text uses its bounded record payload. When an embedded NUL is followed by a run of control bytes, the reader removes that sequence and maps serialized style offsets to byte positions in the decoded text. Optional style entries expose face, font and size fields alongside their offsets. Callers own rendering, clipping and interpretation of signed link targets. [InfoCardCheck](../tests/InfoCardCheck.cpp) covers malformed records and checks all 53 cards with referenced text from the pinned installation.

[CardViewer](../native/CardViewer.h) paints decoded entries through caller-supplied image and text resolvers. It clips images and glyphs to the viewport, wraps text by font advance, and measures each text frame before applying the scroll offset. Click matching returns the topmost overlapping entry's signed link ID. [InfoPanel](../native/InfoPanel.cpp) owns the document history, popup, scroll and asset caches. The desktop supplies keyboard focus and the current window geometry. The panel uses font 1 for body text and font 4 for the `0x100` emphasis face. Two-color yellow-on-white link bitmaps receive dark link ink in the card cache. Multicolor images use their original palette indices. [Card renderer checks](../tests/CardViewerCheck.cpp) · [Desktop checks with installed cards](../tests/DesktopCheck.cpp)

The installed catalog check renders all 53 card records and their referenced text. It resolves 35 distinct present bitmap IDs and tolerates the 18 absent ones. The desktop test opens the 51 pages reachable from Top, opens and dismisses all 28 reachable text popups, and verifies dark ink on all 20 two-color link bitmaps. Cards 127 and 129 are exercised through the shared renderer. [Catalog check](../tests/InfoCardCheck.cpp) · [Desktop navigation checks](../tests/DesktopCheck.cpp)

## Ground and life tiles

[Tiles](../native/Tiles.h) draws one 16 × 16 tile from the shipped archives. Ground banks have 256 tiles arranged as four consecutive two-byte color planes per row. Terrain set 0 uses kind 9 record 10 for the yard. Terrain set 1 uses record 9 for the house. Surface map bytes are direct ground IDs. Nest map bytes convert to ground IDs by subtracting `0x70` and wrapping to eight bits. Nest entrance `0x18` therefore uses ground `0xa8`, and untouched soil `0x2e` uses ground `0xbe`. Life bank 14 serves the surface, and life bank 13 serves the nests. Their 16 rows each carry two mask words followed by four color-plane words.

At and below the waterline, a nest query presents flooded floor as `0x4e` and submerged soil as its dry byte plus `0x2f`. Existing tile lookup therefore selects `0xde` for a flooded opening and `0xed` for submerged untouched soil. The stored dry terrain determines what reappears as water recedes. The silent regression compares all 256 RGB pixels of each tile in both nest views and checks the dry row immediately above. [Nest display mapping](../foundation/Nest.cpp) · [Flood artwork check](../tests/YardLifeCheck.cpp)

The non-EMS VGA compositor applies the coverage mask to select sprite or ground for each pixel. The logical life selector controls the second mask, which XORs all four color planes in mode 0, only plane 1 in mode 3, and no plane in mode 1. The DOS selector override `0xf0–0xff` uses mode 0. Character state resolves to logical life tile IDs before calling `Tiles::draw`.

| Life state with direction added | Surface | Nest |
| --- | --- | --- |
| Player worker (`MeBase = 0`) | `0x390` | `0x310` |
| Regular black queen head | `0x160` | `0x260` |
| Regular black queen tail | `0x168` | `0x268` |
| Player queen head (`MeBase = 0`) | `0x3e0` | `0x360` |
| Player queen tail (`MeBase = 0`) | `0x3e8` | `0x368` |

The Quick Game worker and black queen start facing direction 2. A regular ant's mapped life byte already encodes the direction. The player markers `0xff` and `0xfe` instead use current player caste and direction.

The corpse layer uses the black and red pixels from ground tiles `0x98–0x9f` in the installed banks. The yellow ant uses the same shape with yellow highlights. The Local View draws terrain or the scent heat map first, then corpses, ground brood, and living ants. Each sprite's mask lets the layers beneath show through its transparent pixels. The DOS save format stores corpse art as floor tiles. Import restores each corpse as a separate timed overlay. Indoor tiles encode the floor beneath the corpse. Outdoor and underground corpse tiles restore an ordinary floor tile beneath the overlay. A restored corpse starts with its full 512-tick lifetime because the save has no corpse age field. Export keeps the corpse art where a corresponding floor tile exists and uses the black colony art for the yellow ant. Cells with food, an entrance, or other special terrain save the terrain alone. [Sprite masks and compositing](../native/Tiles.cpp) · [DOS save bridge](../foundation/ColonyDosSave.cpp)

## Evidence and checks

The reconstruction's `database_index.c`, `database_records.c`, and `lzss.asm` establish record recall. `screen_rects.c`, `planar_raster.asm`, `planar_sprites.asm`, and `bios_bitmap.asm` establish the picture and palette paths. `edit_view.c` establishes ground and life selectors, and `planar_mode_blits.asm` establishes all 16 rows of the native life compositing formulas. The startup choices come from `dos_config.c` and the shipped window records.

[ResourcesCheck](../tests/ResourcesCheck.cpp) runs in `AntColonySimCheck` against prepared DOS data with the sound archive. It checks the independently pinned DOS corpus hash across 840 records and verifies every decoded bitmap, the VGA palette, and the external fonts. [TilesCheck](../tests/TilesCheck.cpp) checks independent pixel hashes from the same archives, including the three mask modes, nest ground, and surface and nest life banks. The frontend checks cover whole-screen presentation.



The Windows host uses `branding/engine.ico` for the application icon. The game loads its original title images from the player's prepared archives. [Icon provenance](source-release-review.md#application-icon)
