# Contributing

Before committing, run the local CMake, CTest and Python checks from the repository root. [Local verification procedure](docs/build-portability.md#local-checks-before-committing)

For compatibility changes, describe the player-visible behavior, native implementation and verification. Record the provenance of new data, code and fixtures. Identify a reference function or observed behavior for compatibility values. Identify a source file, revision and applicable license for material taken from an external project. Keep these two cases distinct in review.

Keep game archives, executables, original save files, decoded resources, extracted tables and local comparisons under ignored working paths. Use synthetic fixtures for tests that need to run without the original installation. Put tests that compare the external installation behind an explicit data path and use the offline audio sink. Keep local installation and settings paths out of examples. [Portable builds and tests](docs/build-portability.md)

Submit code and assets you can license under the project's MIT License, or identify the applicable third-party terms and notices. Record provenance for new files and update the review manifest when preparing a release. [MIT License](LICENSE) · [Source and distribution review](docs/source-release-review.md)
