# Game animations

The desktop uses elapsed time for modal pictures, opening screens and credits. Local ant movement, brood, combat, and Yard actors follow committed simulation turns. A modal event can pause simulation while its own frames advance. When a picture accepts dismissal, the desktop consumes the key or click before handling gameplay. [Desktop presentation](../native/GameDesktop.cpp) · [Opening](../native/Opening.cpp)

| Presentation | Behavior |
| --- | --- |
| Founding and rebirth | **Start Brood** shows the egg stages beside the resident queen before control passes to the first worker. Starvation plays a struggle at the death site. Other deaths go straight to their encounter clip or message. The camera stays at the death site until dismissal, then follows the replacement. Control from brood shows egg stages and can display an illustrated notification. |
| Encounters and hazards | The **Events** option controls illustrated cards for encounters and hazards. Spider capture can loop until dismissed. A pit can show a sequence before the death card. |
| Local view and Yard | Ant sprites show direction, caste, and cargo. Spider poses, caterpillar segments, brood, and fight tiles follow the current simulation. Yard views draw visible people, pets, weather, and mating swarms. |
| Campaign ending | The Full Game victory scene precedes the final result. A defeat and a restored finished game open the result directly. |

The importer adds overlay picture IDs, offsets and frame timing for food sharing, the ant-lion pit and spider capture to the required local edition profile. The picture pixels and layout resources come from the player's installed archives. [Edition profile](resources.md#local-edition-profile) · [Event picture queue](../native/EventPictures.h) · [Yard panel](../native/YardPanel.cpp)

Frames consist of a base picture and optional masked overlays, clipped to the dialog. Timed cards advance as elapsed time accumulates. A held card keeps its last frame until dismissed, while a looping card repeats its sequence. The tests exercise clipping, playback phase across irregular updates, input handling, and event display during founding, capture and rain. [Frame player](../native/EventAnimation.h) · [Frame tests](../tests/EventAnimationCheck.cpp) · [Queue tests](../tests/EventPicturesCheck.cpp) · [Gameplay checks](../tests/EncounterCheck.cpp) · [Yard checks](../tests/YardLifeCheck.cpp)
