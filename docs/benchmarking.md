# Simulation benchmarks

[The benchmark runner](../tools/benchmark.ps1) builds small headless executables against supplied x64 Release libraries. Use the same MSVC toolset, optimization settings, and C runtime for both libraries when comparing revisions. The runner uses the installed Visual Studio 2022 tools. Its executables have an `asInvoker` manifest and exercise the simulation without opening windows or audio devices.

Run the script from PowerShell 7 in the candidate source tree. Supply the baseline source directory and the matching library and prepared data for each build. Both revisions need the AntColonySim C++ interfaces used by the runner.

```powershell
$run = @{
    BaselineRoot = 'C:/bench/baseline'
    BaselineCore = 'C:/bench/baseline/build/x64/Release/AntColonySimCore.lib'
    BaselineData = 'C:/bench/legacy-data'
    CandidateCore = 'C:/bench/candidate/build/x64/Release/AntColonySimCore.lib'
    CandidateData = 'C:/bench/candidate/build/game-data'
    BaselineRuntime = 'MT'
    CandidateRuntime = 'MT'
}
& ./tools/benchmark.ps1 @run
```

The default input is a Quick Game saved by the baseline at turn 2,200 with seed 14,161. Pass `-SavePath` to reuse a different Quick Game snapshot. The same file is used for both builds. The runner reports its SHA-256, both library hashes, the machine, and the operating system. It removes its temporary executables and generated fixture after the run.

| Measurement | Timed work |
| --- | --- |
| Read and restore | Read the `.ANT` file and construct the live simulation. Asset directory setup occurs before timing. |
| One turn per call | Commit 1,100 turns after restore, issuing one 125 ms simulation step per update. |
| Maximum Ultra batch | Commit the same turns in batches of up to 12. This is the maximum update batch at the 250 ms host clamp and 6× Ultra rate. |
| Four-patch transfer fixture | Run and hash 1,000 four-turn fixtures with one, two, and four requested workers. One worker pool per sample is reused across its fixtures. |

The runner verifies equal committed `.ANT` hashes across simulation batch sizes and builds. The transfer fixture checks equal committed hashes across worker counts, with first-tick collision and flooded-entrance retry cases. The separate correctness test also injects opposite completion orders and restores a versioned checkpoint. Transfer timing includes fixture construction, arbitration, scene projection and hashing. These four small fixture patches do not measure a yard of active colonies. Ultra batch timing does not include rendering, display refresh, or audio scheduling. [Architecture checks](../tests/SimulationArchitectureCheck.cpp)

## Historical Phase 1 measurement

An Intel Core i9-13900K with 32 logical processors ran the `f019d12` baseline and a Phase 1 candidate with its version 2 local data pack on Windows 10 build 19045. Both x64 Release libraries used MSVC 19.44.35230 and the static C runtime. The baseline and candidate library SHA-256 prefixes were `9edd56ba0c71` and `60a757eaf0ea`. Five samples used the default seed and fixture. The fixture SHA-256 was `e0ad0fc9a90c847a133eebe863956c53e42881dc6746fc368ebb24f6fba21f85`.

| Measurement | Baseline median | Candidate median |
| --- | ---: | ---: |
| Read and restore | 1.568 ms | 1.555 ms |
| One turn per call | 4,465 turns/s | 4,406 turns/s |
| Maximum Ultra batch | 4,473 turns/s | 4,409 turns/s |
| Full 12-turn update | 2.914 ms | 2.944 ms |

The p95 full-batch times were 3.799 ms and 3.887 ms respectively. Both runs and both batch sizes reached the same complete DOS save hash `55a23db0940767be`. An earlier repeat on the same hardware changed the direction of the throughput difference. These samples provide a baseline for this workload.

The transfer fixture took 9.686 ms per 1,000 runs with one worker, 18.160 ms with two, and 26.974 ms with four. Every worker count produced `90b61b9b4d052f60`. Scheduling overhead exceeded the work saved in these small patches. The measurement does not establish a worker-count preference for expanded gameplay.
