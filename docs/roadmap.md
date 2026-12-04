# Gameplay roadmap

## After 0.1.8

**0.1.8 is the playtested baseline.** Both queens can turn around in narrow tunnels. The yellow worker and breeders can move brood, nest exits follow surface order, and digging takes two strikes. Combat leaves a survivor and a corpse on one tile. The spider can wander out of all four corners.

Surface gathering remains an open experiment. First trace a worker through a repeated circuit and record its heading, legal steps, and local food and home scent at each choice. If the loop occurs on flat or weak scent, try retaining the current heading more often. Compare repeated laps, first discovery and successful deliveries on an established trail against 0.1.7.

**0.2 — Parallel yard simulation and versioned saves.** Keep every patch alive as a real simulated patch and advance patches in parallel. Exchange migrants and other cross-patch events in a deterministic order at tick boundaries. Verify that changing thread scheduling produces the same yard state. The native save stores all patches and can resume a game while the player is elsewhere. Loading a DOS save converts its representable state into the new model; DOS cannot load a 0.2+ native save.

**0.3 — Player symmetry and multiplayer (proposed).** Give red the same colony controls and simulation rules as black, with AI issuing commands through the player interface. Start multiplayer validation with two local game instances: one hosts a saved yard, the other joins through a lobby, and each controls a colony. Compare both views of the world after orders and after saving and resuming the session.

These proposals describe how AntColonySim could grow beyond the DOS game. They are design candidates. Each needs a playable acceptance case, a save compatibility decision, and a maintainer decision before implementation.

| Feature | Playable outcome | First design question or dependency |
| --- | --- | --- |
| Persistent nests | Leave a colony and return to the exact tunnels, brood, food and entrances previously seen. Save while away and restore them later. | Define how inactive colonies evolve. Design a versioned expanded save with an explicit DOS import/export boundary. |
| Continue a victorious Full Game | After the finale and score, choose to keep playing the same yard. Workers keep foraging, breeders can mate, founders can settle and the player can switch between established colonies. | Store the victory separately from the session’s running state. Verify save/load, normal flight and transfer eligibility, and that the finale and score are awarded only once. |
| Spawn as different ant classes | Choose a worker, soldier, breeder, or another supported ant at a defined spawn or respawn point. | Define caste eligibility and what happens when the colony has none available. Preserve the original founder and body-exchange rules on legacy. |
| Higher-resolution assets and high-frame-rate animation | Ants walk, turn and carry loads smoothly at display refresh rate with optional high-resolution art, including at 4K. | Give each asset pack logical dimensions, pivots, animation clips, attachment points and ownership metadata. Keep a fallback to the original pack. |
| Lighting shaders and day/night | Surface shadows move across the yard, nests have a different lighting treatment and dusk changes how the yard looks. | Define the authoritative world clock and light sources, then derive shader parameters and shadow casters from snapshots. Choose any gameplay effects of darkness separately. |
| Snow and seasons | Snow accumulates over tunnels, plants change with the seasons and thaw can swell a stream. | Define temperature, precipitation, accumulation and melt, plus interactions with water, habitat and food. |
| Red AI difficulty | Select a difficulty and see a measurable change in the red colony’s decisions or challenge. | Define which behaviors vary and benchmark multiple seeds against the legacy AI. |
| Multiplayer | Share one running world with other players. | Decide command ownership, simulation authority, randomness, pause/speed and save/resume semantics. The original suggestion said “multiplier”. The four-player request suggests multiplayer as the working interpretation. A separate multiplier mechanic can be added if intended. |
| Four-player mode | Four players can act in one match with clear colony ownership, identification and win conditions. | Decide between four colonies and shared control. First prove two-player synchronization and reconnection. |
| More insects | Encounter additional species with distinguishable behavior and ecological effects. | Give each species a food source, movement, interaction, and role in the colony’s economy. |
| Aphid farming | Workers tend aphids, obtain honeydew and protect or relocate the herd. | Specify the aphid lifecycle, host plants, rewards and the cost of assigning workers. |
| Trees and bushes | Vegetation changes where colonies find food, aphids, cover and routes. | Decide how plants occupy space above and below ground and how entrances remain reachable. |
| Fluid simulation and streams | Rain feeds runoff, a stream crosses patch boundaries and water entering a low nest mouth can flood a chamber. | Model water volume, terrain elevation, flow, drainage and infiltration on a fixed simulation step. Define safe crossings and conservation at patch boundaries. |
| Disasters, including an exterminator | A player receives a warning, watches a hazard spread or act, and can mitigate its effects or rebuild. | Give disasters a common lifecycle. Prototype exterminator treatment first, then consider storms, drought, frost or landscaping damage. |
| More food varieties | Foragers choose among sources that differ in collection, transport, storage or nutritional value. | Establish the food and cargo representation first, then measure how the change affects the queen and brood. |

## Three playable prototypes

**A storm crosses the yard.** Start with a height field and a water volume per surface cell. At each fixed step calculate downhill flux from the previous state, limit total outflow to the available water and apply the transfers together. Use the inter-patch tick exchange for boundary flux. Add rain as a source and drainage, evaporation and infiltration as explicit sinks or transfers into the nest. A two-patch basin should account for every unit of water and reach the same depths with different thread counts. Then let ants reroute, strand or drown according to depth and flow. The renderer can interpolate ripples and reflections between committed states. Profile the grid resolution and update frequency against the multi-colony workload before choosing a more expensive solver.

**A disaster reaches a colony.** Give each event a trigger, affected region, warning period, active behavior, lingering effects and recovery condition. An exterminator might treat a strip of the yard, leave a decaying hazard and force a colony to find a different exit. A storm uses the same lifecycle but drives the fluid system. A drought reduces water inputs over a season. Let event definitions own timing and severity, and let each event supply its specific behavior. Persist the event ID, phase, footprint and remaining effects so loading mid-treatment neither repeats the warning nor applies damage twice. Validate that the player gets a readable warning and at least one meaningful response where the event design promises one.

**One year in one patch.** Run a fixed simulation clock through day, night and a seasonal transition. The high-resolution pack supplies animation frames or poses, masks, material data and attachment points. Interpolate successive snapshots and sample animation at each V-sync, including on high-refresh displays. A worker’s jaws should still meet the food when the pickup happens, and a skipped frame should still produce one pickup sound. Use the depth-aware Vulkan renderer for sprites and shadow casters, draw blended water and snow in their own passes, and apply sun direction and ambient light from the clock. Snow accumulation changes the authoritative surface state only when a rule uses it, such as blocked routes or meltwater. Test at multiple refresh rates and at 4K with the same input trace. Compare simulation hashes, frame times and visual alignment under load.

## Suggested first increments

Start with persistent nests as an end-to-end save and simulation feature. Test leaving a marked chamber, saving elsewhere, and returning after a reload. Next, use explicit actor identity and caste to prototype selectable spawning. Food varieties, plants, aphids and insects can then share the same resource and habitat rules. Build the two-patch storm before introducing seasonal snowmelt. Exercise disaster recovery with one exterminator event before combining events or tuning difficulty.

Treat multiplayer as its own design and verification effort. A minimal two-player session should reproduce the same game state for both players before scaling to four. High-resolution artwork can progress independently after the asset boundary exists. Choose the first features and their order again before implementation begins.

For each new proposal, append its intended player experience, dependencies, save implications and a small acceptance scenario. Promote entries into implementation work only after the maintainer selects them.
