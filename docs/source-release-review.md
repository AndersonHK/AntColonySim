# Source and distribution review

AntColonySim is an unofficial native C++ fan remake for the English DOS VGA edition of SimAnt. The maintainer licenses the original project contributions under his control under MIT. The named rights holders retain rights in the original game, its content and its trademarks. [License](../LICENSE) · [Notices](../NOTICE.md)

## Implementation history

Development included comparisons with a matching DOS reconstruction, the original executable and captures from a lawfully installed game. The pinned reconstruction has component-specific licenses for some dependencies. The project found no license covering the reconstruction as a whole at that revision. Compatibility tests can establish identical results; source review separately considers the origins of the implementation and its data. [Pinned reconstruction](https://github.com/missingno7/simant_recon/tree/544f6cfc94617d786a87c1ac46c5d359f4dda9de) · [GitHub licensing guidance](https://docs.github.com/en/repositories/managing-your-repositorys-settings-and-features/customizing-your-repository/licensing-a-repository)

The save codec exposes the named fields its callers use and preserves the rest of the DOS file byte for byte. The offline room importer reads the drawing sequence from the user's verified executable with a bounded 16-bit instruction decoder. The simulation and renderer consume native data structures. The decoder's tests contain synthetic inputs. Original saves, game instruction streams, extracted scenes, art, audio, fonts and test captures stay outside the source distribution. [Save codec](../foundation/DosSimSave.cpp) · [Room importer](../tools/import_rooms.h) · [Data requirements](resources.md)

Source review also checked the candidate for assembly listings and long duplicate fragments against the pinned reference. The token comparison included a pass with identifiers normalized, followed by file-level review of behavior, data and development history. A restructured translation can escape a text match, so each component needs its own provenance decision.

## Documentation screenshots

The Full Game and Strategic Yard screenshots in the README were supplied by the player for publication in the project documentation. They depict original game artwork and are outside the MIT grant and the Windows package inventory. EA's fan-content policy distinguishes fan sites from game revivals and fan games. [EA content policy](https://help.ea.com/en/articles/security-and-rules/ea-content-policy/)

## Application icon

The AntColonySim icon shows an ant carrying food under the project's own title. It is an AI-assisted illustration developed with visual references that included DOS game artwork. The maintainer licenses the rights he controls in the new project artwork under MIT. References to SimAnt identify the compatible game. Rights in original artwork and third-party trademarks remain with their holders. The public verifier compares all seven executable icon frames against the approved public icon. [Project icon](../branding/engine.ico) · [Package checker](../tools/package_windows.py)

## Release checks

Each source review records a file, its SHA-256 digest, the proposed disposition, and evidence. A pending provenance hold blocks publication of the complete engine. The package checks verify the allowed files, Windows resources, private-data exclusions and path metadata. A local test package is a separate milestone from a cleared public release. [Source exporter](../tools/source_distribution.py) · [Package checks](../tools/verify_windows_package.py)

The public repository began with a root commit containing the approved source and a verification manifest. The maintainer archived the earlier development history and review evidence separately. Ongoing work uses the AntColonySim repository. Before publishing a release, build and test the reviewed tree and verify its commit, manifest and archive hashes. [Reviewed-source verification](../tools/verify_reviewed_source.py)
