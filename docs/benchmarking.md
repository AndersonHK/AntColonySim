# Simulation benchmarks

## Persistent yard

Run the Release headless checker with prepared game data. Each invocation uses the same seed, advances one committed 125 ms simulation tick per update, and measures three Full Game workloads.

```powershell
$check = './build/x64/Release/AntColonySimCheck.exe'
$data = './build/x64/Release/data'
& $check --benchmark 1000 1 $data
& $check --benchmark 1000 2 $data
& $check --benchmark 1000 32 $data
& $check --check-native $data
& $check --check-native-soak 1000 $data
```

| Workload | Initial state |
| --- | --- |
| Sparse | The player founds one black colony in the starting patch, which also has a red colony. |
| Mature | An imported yard contains 12 additional established black colonies. The engine builds the local nests and populations from the DOS occupancy summaries and patch seeds. |
| Contested | The imported yard contains 12 additional red colonies and 10 additional black colonies. The player places black queens on the two remaining red sites, waits for them to lay brood, and transfers to one before timing starts. |

The benchmark prints nearest-rank p50, p95 and p99 committed tick times, maximum tick time, throughput, scheduled and occupied patch counts, and the coordinates and tick of the slowest patch job. Tick timings include the per-patch timing instrumentation. Five additional samples measure native snapshot encoding, atomic file writes, file reads and in-memory restore at the final tick. Writes and reads use a temporary directory on the local machine and include snapshot framing validation. The snapshot length and final FNV-1a hash describe the complete saved state. Resident memory reports the process working set before the workload, after startup and after the measured ticks. The samples include assets and allocator reuse across workloads in the same process.

The short acceptance check compares every tick in a contested yard across worker counts and across save and restore. It visits the contested patches and verifies that they also advance while offscreen. The opt-in soak check compares native snapshot hashes every 64 ticks and at the final tick. On a mismatch it replays the disputed interval to locate the first divergent tick.

### 0.2.0 Windows Release measurement

These runs used 0.2.0 with exact DOS population import and queued founder arrivals. The build used MSVC x64 Release on an Intel Core i9-13900K with 32 logical processors and Windows 10 build 19045. The measured checker's SHA-256 was `f3343921a46909328382f89a052b476246e6fda1295ae38a7d89634991a0ccfe`. Each row measures 1,000 committed ticks on seed 14,161. All 192 patches were scheduled. The sparse and mature yards stayed at 1 and 13 occupied patches respectively. The contested yard grew from 13 to 28 occupied patches and had 13 contested patches at the final tick.

| Workload | Workers | p50 (ms) | p95 (ms) | p99 (ms) | Max (ms) | Ticks/s | Slowest patch job |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Sparse | 1 | 0.535 | 1.441 | 2.394 | 2.837 | 1,755 | (11, 8), 0.748 ms |
| Sparse | 2 | 0.395 | 0.802 | 1.158 | 1.274 | 2,606 | (11, 8), 0.899 ms |
| Sparse | 32 | 0.365 | 0.612 | 0.762 | 0.831 | 3,156 | (11, 8), 0.769 ms |
| Mature | 1 | 1.934 | 4.915 | 5.914 | 12.638 | 449 | (10, 6), 1.746 ms |
| Mature | 2 | 0.989 | 2.354 | 2.851 | 3.580 | 896 | (11, 8), 0.987 ms |
| Mature | 32 | 0.388 | 0.709 | 0.854 | 1.052 | 2,277 | (11, 8), 0.976 ms |
| Contested | 1 | 4.502 | 10.407 | 12.085 | 14.936 | 197 | (9, 7), 2.022 ms |
| Contested | 2 | 2.220 | 5.082 | 5.803 | 7.151 | 401 | (9, 6), 1.399 ms |
| Contested | 32 | 0.681 | 1.112 | 1.224 | 1.506 | 1,342 | (9, 6), 1.425 ms |

The save timings and working sets below are from the 32-worker runs. Snapshot sizes and final hashes matched across all three worker counts.

| Workload | Snapshot bytes | Encode p50 (ms) | Write p50 (ms) | Read p50 (ms) | Restore p50 (ms) | Post-tick RSS (MiB) | Final FNV-1a |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Sparse | 19,546,674 | 45.284 | 39.562 | 33.411 | 55.858 | 77.5 | `58570bb2a76b9ee2` |
| Mature | 20,214,365 | 47.539 | 41.057 | 34.436 | 57.583 | 79.4 | `00280dec2e01b488` |
| Contested | 21,515,784 | 50.230 | 43.271 | 36.564 | 59.581 | 81.5 | `9d1ad707f6eb64ff` |

The separate 1,000-tick soak replay visited three contested patches and matched all 16 checkpoints at one, two and 32 workers. Its final snapshot hash was `2aaa20bcf2f00c20`.

## Native Full Game saves at Ultra speed

Use the Release headless checker and prepared game data. The input save is read-only. Pass `default` to use the game's hardware-concurrency worker setting, or pass a positive worker count.

```powershell
& $check --benchmark-save 'C:/saves/Late Game.antx' 1000 default $data
& $check --benchmark-save 'C:/saves/Late Game.antx' 1000 1 $data
```

The simulation phase commits one turn per call with patch profiling disabled. It reports nearest-rank tick percentiles, aggregate throughput, committed-state hash, and yard occupancy and adult population before and after the run. A Full Game schedules all 192 patches every turn. Occupied patches have adults from either colony, and contested patches have adults from both. The yard census includes the living player ant on the active patch.

The desktop phase reloads the same save, selects Ultra through the Speed menu, and measures updates on a 16 ms timer over the wall time that Ultra normally needs to commit the requested number of turns. It uses the game's timer scaling and clamp, per-update event pauses, desktop observation, indexed frame snapshots, and the offline audio worker. The checker reports elapsed wall time, committed turns, desktop update percentiles, updates that exceeded 16 ms, time clamps, simulation pauses, and audio device-open attempts. The simulation clock's 125 ms interval and the desktop's 6× Ultra factor yield a target of 48 turns per second, or 20.833 ms of wall time per turn. The displayed speed selector value is a preset identifier and its numeric value differs from the actual timer scaling. Vulkan submission and presentation, display refresh, OS message traffic, and autosave are outside this measurement.

### Late-game 0.2.0 baseline

The native `0.2 Late Game` save starts at turn 6,570 with 1,208 black adults and 3,368 red adults across 192 occupied and contested patches. After 1,000 simulation turns it had 1,328 black adults and 4,672 red adults, with all patches still contested. The committed simulation hash matched across worker counts (`922d2eeda63ffb21`). The input file SHA-256 was `be7e8dc0e817f6f3b0cd3d49fae56422ca7ec8695085e8687d09ffaf02942165`.

The device-free Windows x64 Release measurement used the 0.2.0 core and offline audio libraries on the same i9-13900K system as above. Both paced runs prepared a 640×480 indexed desktop with music and sound enabled. Audio was mixed offline and device-open attempts stayed at zero.

| Workers | Sim p50 (ms) | Sim p95 (ms) | Sim p99 (ms) | Sim turns/s | Paced turns/s | Desktop update p95 (ms) | Updates over 16 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Default (32) | 2.833 | 7.152 | 7.740 | 306.318 | 47.984 | 16.005 | 64/1,273 |
| Serial (1) | 40.755 | 108.204 | 110.528 | 21.271 | 21.293 | 605.786 | 41/41 |

With the default workers, Ultra committed 1,000 turns in 20.840 seconds. Some desktop updates exceeded the timer interval, and none hit the 250 ms elapsed-time clamp. Serial execution committed 462 turns in 21.697 seconds and clamped 37 updates. Serial also fell short of the 48 turns per second target in the simulation-only phase.

### Late-game snapshot revision 2 measurement

The Windows x64 Release checker loaded the same save and reached the same adult counts after 1,000 simulation turns. The committed simulation hash matched across worker counts (`8285cc4bb893c0ba`). The measured checker SHA-256 was `52e3fd19d755f67bc1fae0d4ba3da6c2e86305991db6ded0e10c313f7db1b21a`. This checker and the 0.2.0 baseline used separate Release build routes.

| Workers | Sim p50 (ms) | Sim p95 (ms) | Sim p99 (ms) | Sim max (ms) | Sim turns/s | Paced turns/s | Desktop update p95 (ms) | Updates over 16 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Default (32) | 2.863 | 7.306 | 7.626 | 8.115 | 303.305 | 47.985 | 12.808 | 15/1,291 |
| Serial (1) | 67.118 | 185.622 | 189.607 | 228.532 | 13.507 | 12.462 | 1,040.605 | 25/25 |

With desktop frame preparation and offline audio, the default workers committed 1,000 turns in 20.840 seconds, sustaining 5.998× simulation speed. Desktop update p50 and p99 were 6.430 and 16.530 ms. No updates hit the elapsed-time clamp or suspended the simulation. Serial execution committed 281 turns in 22.549 seconds, sustaining 1.558× simulation speed and clamping 23 updates. Both paced runs mixed audio and recorded zero audio device opens.

## Historical DOS and scheduler benchmarks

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

### Historical Phase 1 measurement

An Intel Core i9-13900K with 32 logical processors ran the `f019d12` baseline and a Phase 1 candidate with its version 2 local data pack on Windows 10 build 19045. Both x64 Release libraries used MSVC 19.44.35230 and the static C runtime. The baseline and candidate library SHA-256 prefixes were `9edd56ba0c71` and `60a757eaf0ea`. Five samples used the default seed and fixture. The fixture SHA-256 was `e0ad0fc9a90c847a133eebe863956c53e42881dc6746fc368ebb24f6fba21f85`.

| Measurement | Baseline median | Candidate median |
| --- | ---: | ---: |
| Read and restore | 1.568 ms | 1.555 ms |
| One turn per call | 4,465 turns/s | 4,406 turns/s |
| Maximum Ultra batch | 4,473 turns/s | 4,409 turns/s |
| Full 12-turn update | 2.914 ms | 2.944 ms |

The p95 full-batch times were 3.799 ms and 3.887 ms respectively. Both runs and both batch sizes reached the same complete DOS save hash `55a23db0940767be`. An earlier repeat on the same hardware changed the direction of the throughput difference. These samples provide a baseline for this workload.

The transfer fixture took 9.686 ms per 1,000 runs with one worker, 18.160 ms with two, and 26.974 ms with four. Every worker count produced `90b61b9b4d052f60`. Scheduling overhead exceeded the work saved in these small patches. The measurement does not establish a worker-count preference for expanded gameplay.
