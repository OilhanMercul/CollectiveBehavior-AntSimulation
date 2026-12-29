# Open-arena batch runs (report 2)

`headless_arena.cpp` is the open-arena scene (scene 7) of `antsim.cpp` (main @ 7567e30) without rendering:
same entry/return scheduling, velocity planner with the Perna et al. turning rule, pheromone grid
(sensing, deposition, evaporation), border alignment and ant-ant contacts with friction.
Its reconstructed upward velocity is set to zero after positional corrections, matching scene 7's
zero-restitution vertical contact response while preserving the corrected positions.

    g++ -O3 -o headless_arena headless_arena.cpp
    mkdir -p runs && ./runall.sh          # 12 seeds x configs A, B; 6 seeds x C, D (about 40 min on 2 cores)
    python3 analyse.py                   # figures and fig/results.json

Arguments: `SEED CONTACTS(0/1) EVAP(0/1) VARIANT(0 = Eq. 3, 1 = T0 variant) MINUTES OUTPREFIX`.

- `sensor_test.cpp`: code-verification tests of the sensing sectors (include headless_arena.cpp).
- `diag.cpp`: same as headless_arena.cpp, also prints mean speed and slow ants to stderr (speed numbers in report 2).

Note: antsim.cpp uses a fixed seed (42) for scene 7; the batch runs use seeds 1-12.
Experimental curves in analyse.py were read off Fig. 2 of Perna et al. (2012) by eye (approximate).
