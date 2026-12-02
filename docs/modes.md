# Scenario modes

Tutorial, Full Game, and Experimental use the same terrain, local colony updates and ant actions as Quick Game. Each mode has its own start, controls, and objective. The native tutorial covers a shorter lesson sequence. The campaign uses the DOS yard dimensions, expansion radius and victory conditions. Editor tools operate directly on the native simulation.

## Tutorial

Click the instruction strip or press Enter to begin. Follow the guidance through excavation, emergence, surface movement, food collection, return to the black nest, food storage and an activity allocation change. The tutorial advances on the resulting world state, so clicking a patch of dirt without excavating it or entering the nest without a ration leaves the current task active. The gathering lesson supplies a food tile close to the ant and updates the target if that food is consumed. After changing the activity balance, you can continue to play in the same colony.

## Full Game

Full Game opens the local view in front of the Map, Behavior and Caste windows. You control a winged yellow queen on bare ground in the west half of the map. Hold the primary mouse button on her and release over **Dig Hole** or **Start Brood**. The original shortcuts are **1** and **2**. Double-click the center of a clear 3 × 3 soil footprint or use **Tools → Dig Hole** while standing there. A rock outside the footprint can remain beside the site. The shaft requires an unoccupied landing underground. From row three or deeper in the black nest, face away from two dry cells and choose **Tools → Start Brood**. The queen settles where she stands, and control passes to a healthy worker two cells behind her. Native saves preserve the controlled caste before and after this transition, including a queued dig order before the queen reaches her site. A capture that ends the campaign removes the founder from the patch census and stays final when the save is reopened.

Use caste allocation to raise breeders. **Mate** opens a 200-turn recruitment window. **Auto Mate** starts the same window when the black queen is alive, a breeder is available, and there is room in the swarm. It waits for an earlier recruitment window and departing breeders to finish. Auto Mate starts off in each new or loaded game. DOS saves still preserve flights already underway.

Recruited breeders walk out of the nest and attempt to fly from the surface. They can depart after recruitment closes, and each flight has a chance to add a queen to storage. **Place Queen** uses one stored queen to establish a black colony up to three rows and columns away. With automatic placement enabled, available queens establish separate colonies as soon as legal sites are available, favoring uncontested sites and then the house. The active patch is skipped. Queens stay in reserve when every nearby site is already claimed. Transferring clears both sides’ airborne swarms and stored founders. Caste and activity allocations and recruitment timers carry over.

Every 32 yard turns the active patch records its last adult census and the other patches evolve. On transfer the destination seed recreates its surface and the stored black and red totals determine how many adults start above ground and how extensively each side excavates. Underground, each occupied colony starts with a queen. Brood and underground food start empty. Loading a save restores the terrain and population recorded for its active patch. Returning after a transfer rebuilds the destination from its seed and census. [Patch transfer](../native/QuickGame.cpp) · [Nest construction](../foundation/NestConstruction.h) · [Transfer checks](../tests/ScenarioDesktopCheck.cpp)

The house goes up for sale when ants occupy more than 24 indoor sites. The campaign is won when the house is for sale and the last red colony is gone. Either milestone alone allows play to continue. Once both are achieved, simulation stops, the house-sale finale plays, and acknowledging the final score returns to the scenario chooser. A loss goes directly to the result. The Yard status line displays a single message when a flight or placement prompt coincides with the outcome. Losing the last black nest and the controlled ant ends the campaign when the queen reserve is empty.

The campaign records starts and losses for each color as colonies appear and disappear on patches. Refounding a lost site counts as another start. These totals are rebuilt when a saved campaign is restored. [Campaign history](../foundation/Scenario.cpp) · [Scenario checks](../tests/ScenarioCheck.cpp)

## Experimental

Start with two colonies on the surface and select a tool before clicking the map. Colonies continue to act, and the speed control can pause them while you edit. Editor changes use the real terrain, food, actors and scent fields. A double left-click repeats the selected edit. Right-click or hold Alt to erase, fill or apply the alternate action for the selected tool.

| Tool | Effect |
| --- | --- |
| Barrier | Click or drag to build a connected wall on the surface. The alternate action erases the terrain obstacle and updates adjacent wall segments. |
| Pebbles | Click or drag to place traversable pebbles on the surface. |
| Dig | Left-click dirt to excavate. Right-click an unoccupied floor tile to fill it. Works underground below the entrance row. |
| Black ant or red ant | Left-click an empty surface tile or a tunnel in that color's nest to add an autonomous ant. |
| Food | Add one piece to a usable cell. The alternate action clears its entire pile and updates stock immediately. |
| Scatter food | Place food across nearby usable cells. The alternate action clears the food piles it reaches. |
| Scent | Left-click to increase a selected home, food or alarm scent cell. Right-click to fade it. Food and home scent guide colony movement. Alarm scent attracts soldiers. |
| Insecticide | Left-click to remove an ant or brood at the target, or to dose a caterpillar. Right-click treats the surrounding three by three tiles. |

## Caterpillar

Quick Game, Full Game and Experimental support a caterpillar where the seed provides enough clear surface ground. The head chooses the next open tile and the body follows its previous positions. Right-click any segment to pursue it with the controlled ant. Soldiers that meet it also attack. A third hit clears the body and leaves food on its former tiles. Experimental insecticide applies one hit per click.

## Ownership and verification

[Scenario state](../foundation/Scenario.h) owns lesson and campaign progression. [QuickGame](../native/QuickGame.cpp) routes commands through the active simulation and restores the active scenario from its DOS state records. [Scenario tools](../foundation/ScenarioTools.cpp) update colony actors and scent fields. [Caterpillar](../foundation/Caterpillar.cpp) owns the segmented body and has a separate random sequence. [ScenarioCheck](../tests/ScenarioCheck.cpp) drives the tutorial to completion, founds and transfers a colony, checks victory and loss, and verifies editor changes, caterpillar attacks and direct state restoration headlessly.

[ScenarioDesktopCheck](../tests/ScenarioDesktopCheck.cpp) drives the chooser and desktop controls for each mode, exercises Save As and Load dispatch, and checks DOS-format saves using temporary files. It starts a Full Game mating flight from the desktop and places and transfers to its new colony in both moved and restored Yard windows.

The Full Game flight check follows a breeder from the nest to the surface and into the swarm in two seeded games. Seed 9 completes recruitment without storing a queen. Seed 2 retains a queen and permits manual placement and transfer. Both outcomes persist through disk saves and restores. [Scenario checks](../tests/ScenarioCheck.cpp)
