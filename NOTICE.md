# Notices

AntColonySim is an unofficial native fan remake for the original DOS edition of SimAnt. Maxis made the original game. References to SimAnt, Maxis, and the game interfaces identify the original for compatibility. No endorsement by the original publisher or rights holders is claimed.

A compatible original installation supplies the game's graphics, fonts, music, sound effects and dialogs. Keep the installation and any imported data local. [Data requirements](docs/resources.md)

The gameplay screenshots in the README show AntColonySim running with the player's DOS data. The depicted SimAnt artwork belongs to its original rights holders and falls outside the project's MIT grant.

Anderson Klein licenses the project contributions he controls under MIT, including code, documentation and his rights in the AI-assisted AntColonySim icon. Original game content and third-party trademarks belong to their respective holders. [MIT License](LICENSE) · [Artwork provenance](docs/source-release-review.md#application-icon)

The Windows build uses the Microsoft Visual C++ toolchain and Windows SDK, Vulkan SDK headers and shader compiler, and the installed Vulkan and XAudio2 runtime interfaces. The portable build can select SDL3, with platform-specific SHA-256 providers for the importer such as CommonCrypto and OpenSSL. These are separate dependencies with their own terms. A package that later includes a third-party runtime will need its own exact file and notice inventory. [Microsoft redistribution information](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files) · [Vulkan headers license](https://github.com/KhronosGroup/Vulkan-Headers/blob/main/LICENSE.md)

The Visual Studio Release configuration links the Microsoft C/C++ runtime statically. Windows binary redistribution is subject to the applicable Microsoft toolchain terms. The source repository does not package that runtime separately. [Microsoft redistribution terms and file list](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution)
