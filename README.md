# Distributed Battleship with MPI

A distributed-memory implementation of Battleship written in C11 using MS-MPI. A central referee process (`Rank 0`) coordinates two independent, concurrent 15×15 Battleship matches across five MPI processes using non-blocking communication, strict anti-cheat validation, and token-synchronized console output.

**Author:** Faaiz Wunnam Zakaria (`U23LYAZ803`)  
**Course:** Parallel Computers — Istanbul Ticaret University (December 2026)

---

## Architecture & Game Rules

* **Process Roles:**
  * **Rank 0 (Referee):** Single authority that validates initial ship placements, stores all true boards, resolves shots, enforces turn order, and collects end-of-game statistics.
  * **Ranks 1 & 2 (Match 1):** Player A vs. Player B.
  * **Ranks 3 & 4 (Match 2):** Player C vs. Player D (omitted when launched with `-n 3` for a single-match run).
* **Board & Fleet Representation:**
  * Each player board is stored as a flat one-dimensional `int[225]` array using manual index arithmetic (`index = row * 15 + col`); 2D arrays are not used.
  * Each fleet consists of **12 ships totaling 41 cells**: 1 Carrier (6), 2 Cruisers (5), 2 Battleships (4), 3 Submarines (3), and 4 Patrol Boats (2), placed horizontally or vertically without overlap.
* **Host Placement Strategy:**
  * Designed to run across two machines without needing a dedicated third host for the referee: **PC1** runs Ranks `0, 1, 2` (Referee + Match 1) and **PC2** runs Ranks `3, 4` (Match 2), keeping all Match 1 traffic local while Match 2 communicates over the network.

---

## Communication Protocol & Synchronization

| Tag | Direction | Payload & Purpose |
| :--- | :--- | :--- |
| `TAG_BOARD` | Player → Referee | `int[225]` initial ship layout |
| `TAG_BOARD_ACK` | Referee → Player | `0` = accepted, `1` = invalid board (3 strikes = disqualification) |
| `TAG_START` | Referee → Player | `1` = shoot first, `0` = wait for opponent |
| `TAG_SHOT` | Player → Referee | Target cell index (`0..224`) |
| `TAG_RESULT` | Referee → Both Players | `[shooter_rank, index, result_code, ships_remaining]` (`MISS`, `HIT`, `SUNK`, `GAME_OVER`, or penalty codes) |
| `TAG_END` | Referee → Both Players | Winning rank upon fleet elimination or opponent disqualification |
| `TAG_PRINT_TOKEN` | Referee ↔ Player | Sequential token passed to Ranks `1..4` for ordered final board printing |

### Deadlock Prevention & Concurrency
* **Dynamic Event Loop:** Rank 0 polls incoming messages with `MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG)`, servicing whichever match has a ready message so a slow player in one match never stalls the other.
* **Communication-Computation Overlap:** Active shooters post `MPI_Isend` for their shot alongside `MPI_Irecv` for the result, computing their next candidate target while the round-trip is in flight.
* **Strict Request-Reply & Tag Checking:** At most one shot is in flight per match, and all player receives use `MPI_ANY_TAG` to inspect tags on every wait so `TAG_END` disqualification or game-over notices are never missed.
* **Clean Console Output:** Only the Referee prints during gameplay (move logs plus board snapshots every 50 turns), and Rank 0 passes `TAG_PRINT_TOKEN` sequentially to Ranks `1..4` at the end so final boards never interleave.

---

## Repository Structure

* `main.c` — MPI initialization, process-count validation (`-n 3` or `-n 5`), CLI flag parsing (`--cheat`), timing instrumentation (`MPI_Wtime`), and `MPI_Gather` summary.
* `referee.c` — Board validation, central `MPI_Probe` event loop, shot resolution, strike tracking, and print-token coordination.
* `player.c` — Concurrent ship placement, non-blocking shot loop, LIFO neighbor-targeting AI, and `--cheat` test behavior.
* `board.c` — 1D array indexing helpers, ship placement rules, and ASCII board rendering.
* `build.ps1` — PowerShell build wrapper for MinGW GCC and MS-MPI.
* `bench.ps1` — Automated benchmark script for multi-run wall-clock and game-phase timing.
* `hostfile.txt` — MS-MPI two-computer process mapping template.

---

## Prerequisites & Build Instructions

### Requirements
* Windows 10/11 with **Microsoft MPI (MS-MPI)** SDK and Runtime installed (`C:\Program Files (x86)\Microsoft SDKs\MPI` and `C:\Program Files\Microsoft MPI\Bin`).
* **MinGW-w64 GCC** (`gcc` supporting `-std=c11`).

### Compile
Using the included build script from PowerShell:
```powershell
.\build.ps1 main.c referee.c player.c board.c
```

Or invoking `gcc` directly:
```powershell
gcc -std=c11 -O2 -Wall -Wextra main.c referee.c player.c board.c `
    -I "C:\Program Files (x86)\Microsoft SDKs\MPI\Include" `
    -I "C:\Program Files (x86)\Microsoft SDKs\MPI\Include\x64" `
    -L "C:\Program Files (x86)\Microsoft SDKs\MPI\Lib\x64" `
    -lmsmpi -o battleship.exe
```

---

## Running the Program

### Single-Computer Execution
```powershell
# Run 1 match (Referee + Players A, B)
mpiexec -n 3 .\battleship.exe

# Run 2 concurrent matches (Referee + Players A, B, C, D)
mpiexec -n 5 .\battleship.exe

# Run 2 matches with Rank 2 in cheating-player test mode
mpiexec -n 5 .\battleship.exe --cheat
```

### Two-Computer Distributed Execution
1. Place `battleship.exe` at the identical path on both machines (e.g., `C:\mpi_battleship\battleship.exe`).
2. Ensure the MS-MPI Launch Service (`MSMPILaunchSvc`) is running and `smpd.exe` / `mpiexec.exe` are allowed through Windows Firewall on both PCs.
3. Configure `hostfile.txt` using MS-MPI `<hostname> <slots>` syntax:
   ```text
   PC1 3
   PC2 2
   ```
4. Launch across both hosts from PC1:
   ```powershell
   mpiexec -machinefile hostfile.txt -n 5 C:\mpi_battleship\battleship.exe
   ```

---

## Implemented Bonus Features

1. **Neighbor-Targeting AI:** Players hunt randomly until scoring a hit, push the four non-wrapping orthogonal neighbors (`up`, `down`, `left`, `right`) onto a LIFO target stack, and clear the stack once the ship sinks—reducing winning shot counts by ~12–20% compared to pure random guessing (~221 expected shots).
2. **Collective Statistics (`MPI_Gather`):** At the end of execution, all ranks send `[shots, hits]` to Rank 0 via `MPI_Gather` to print per-player shot counts, hit totals, and accuracy percentages.
3. **Cheating-Player Verification (`--cheat`):** Forces Rank 2 to submit invalid ship layouts (empty and diagonal boards), fire out of turn, and fire repeatedly at the same cell—demonstrating that Rank 0 catches all violations, disqualifies Rank 2 after 3 strikes, and lets Match 2 finish unaffected.

---

## Performance Summary

Measured via `MPI_Wtime` across 10 runs per configuration on an Intel Core i7-1160G7 (4 cores / 8 threads, 15.7 GB RAM, Windows 11, MS-MPI shared-memory transport):

| Configuration | Mean Wall-Clock (ms) | Median (ms) | Min / Max (ms) | Game-Phase Mean (ms) |
| :--- | :---: | :---: | :---: | :---: |
| **1 Match (`-n 3`)** | 19.94 | 19.66 | 14.79 / 30.40 | 19.27 |
| **2 Matches (`-n 5`)** | 35.06 | 32.55 | 28.92 / 54.29 | 33.43 |

Running two matches costs **1.76×** the mean wall-clock time of one match because Rank 0 processes all shots sequentially through a single event loop (~43 µs per shot including console I/O) and five polling MPI processes contend for four physical cores.
