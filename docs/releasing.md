# Preparing a release

Run the pre-commit checks locally. To verify an approved release commit, open its clean checkout, put CMake and CTest on your path, and run the following command with the approved commit and SHA-256 values from the release review. The verifier rebuilds the exact source ZIP in temporary storage and runs its synthetic tests. [Pre-commit checks](build-portability.md#local-checks-before-committing)

```sh
python -B tools/verify_reviewed_source.py --commit "<commit-sha>" --ledger-sha256 "<ledger-sha256>" --archive-sha256 "<zip-sha256>"
```

Build the source configuration and run its asset-free tests on a clean checkout. For the Windows packages, also run the regression suite with privately prepared data from the supported English DOS edition. Exercise import from an empty folder, import over an earlier supported preparation, load and save, and startup from the installed executable. Record the exact build, test scope, version and release notes. [Build guide](../README.md#build-and-test) · [Windows packaging](install-msi.md)

Review the license and origin of new code, fixtures and artwork, update the review manifest, and check that only approved file contents will be published. Keep installers, saves, extracted data and original game resources outside the source tree. The MSI and ZIP use the same five application files and package notices. Compare their inventory and checksums with the files installed by the MSI. [Distribution scope](source-release-review.md) · [Contribution guide](../CONTRIBUTING.md)

For the first export from private development history, `tools/prepare_public_repo.py` creates a separate repository from reviewed content. Inspect its single parentless commit and its public verification manifest, then build it again. Subsequent public releases should build on the existing public commit history. Publish reviewed changes from the public checkout and keep the private development remote separate. [First-export tool](../tools/prepare_public_repo.py) · [Tagged source verification](../tools/verify_reviewed_source.py)
