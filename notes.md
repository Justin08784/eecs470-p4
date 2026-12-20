# eecs470 improvement ideas

- DSE lab (optional):
Students build architectural simulators for branch predictor, memory dependence predictor, and/or cache (with or without prefetching).
Course should provide barebones risc-v emulator which student can extend to implement the simulator. Ideally simulator adheres to
later p4 core resource constraints (e.g. cache has at most 32 doubleword lines, memory is 100ns latency).

Goal is to teach students how to do DSE before they start p4 (since RTL implementation is time-consuming).
If graded, this lab can be graded as justification in p4 proposal assignment.

# implementation roadmap
- Implement risc-v emulator
- Do DSE for branch prediction
    - multi-level overriding, steer/flush
    - region-based BTB
    - take inspiration from Exynos (https://people.engr.tamu.edu/djimenez/pdfs/exynos_isca2020.pdf) and Intel/AMD reverse-engineerings
    - How to handle calls/returns + RAS repair?
- Do DSE for (I/D) cache + prefetcher
- Do DSE for memory dependence prediction
- Consistent buffering primitives / conventions. (e.g. does sender en or receiver en?)

- Cleanup Makefile (integrate cflow? hash-based versioning?)