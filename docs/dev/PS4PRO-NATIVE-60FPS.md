# PS4 Pro native 60 FPS performance branch
Baseline: RyGT release 2026-12-03, build d4f4a7942322a5c2621a6f8f0fad6c50bd97e0a2.
The tag commit 98a247a931249dfee0974cdb108edd35e9b0fe36 has the identical source tree
e0b8a5079f98a12259e1f4a8ec4c529576ea3942; the branch uses the exact CI build SHA.

## Acceptance
- PS4 Pro mode, no frame generation (FSR/DLSS frame generation both off).
- Keep the same in-game settings, camera, resolution/upscaler, and driver as baseline.
  PS4 Pro 1080p TV and PS4 Pro 4K TV (checkerboard) are separate test configurations.
  Do not change to base PS4, skip draws, disable necessary sync, or lower image quality
  to meet the target. Test native rendered frames, not generated/presented frames.
- Aim for 60 native FPS with a 16.67 ms frame-time budget in most gameplay scenes,
  including a 20-car start, clear-weather circuit, city circuit, wet night, and replay.
  Report median / p95 / p99 frame times, 1% low FPS, time beyond the budget,
  CPU submission vs. GPU busy time, VRAM, and stalls. Measure cold shader-cache
  loading separately from matched warm-cache runs. Repeat each 60–120 s route three times.
- GT7 is the initial demanding target; the altered renderer lookup is shared with GT Sport.
  Check both if available. Preserve the 2026-12-03 descriptor publication and device-loss fixes.

## PERF-SGT-901: imported view lookup
DirectMemory::FindBuffer previously had a one-range thread-local memo. Its upstream
PERF-GT7-127 comment reports ~10,000 queries per frame in a 20-car race and ~2.5%
of busy recorder time in the map walk. This patch adds one fixed-cost, 64-entry
indexed probe **only under the existing mutex** after the original recent-view miss.
It validates owner, mapping epoch, exclusive range and remaining size; collisions fall
back to the exact map. The original lock-free single-view lookup remains unchanged.
Switch `SHADGT_DIRECT_FIND_MULTI=0` restores the one-view path. Use it for A/B and keep
all other switches unchanged. No new diagnostics on the Release hot path.

Host-only test:
```sh
g++ -O3 -std=c++20 -Wall -Wextra -Werror -pthread -I renderer \
    renderer/ryty_gpu/tests/direct_range_memo_test.cpp -o direct_range_memo_test
./direct_range_memo_test
./direct_range_memo_test --bench
```

Confirmed on the Linux host with GCC 14.2: 500,000 randomized oracle comparisons,
owner/epoch transitions, gaps and zero-length boundaries, including 64-bit range
overflow checks. ASan/UBSan passed with leak detection disabled (host restriction).
In a synthetic alternating-four-view run map walks fell from 10,000 to 4. Five
4-million-lookup trials per workload gave the following medians (ns/lookup;
single thread with a modeled map and mutex, not game telemetry):

| Active views | Baseline | Indexed |
|---:|---:|---:|
| 1 | 4.44 | 4.48 |
| 4 | 30.75 | 15.77 |
| 8 | 27.56 | 15.99 |
| 32 | 32.25 | 31.34 |
| 128 | 31.84 | 32.71 |

This isolated lookup improvement does not demonstrate a whole-game FPS gain.
No Windows renderer build or actual game run is claimed.

## Next profiling targets
1. Establish baseline with exact GPU model, driver, CPU, resolution, Pro TV mode,
   frame generation off, per-game serial, warm shader state. Use existing native
   recorder/timing diagnostics in an optimized diagnostics build, and Release for FPS.
2. CPU bound: compare ordered recorder resource lookup, pipeline/descriptor binding,
   queue waits and command recording. Reduce redundant work while preserving
   descriptor publication, resource ownership and GPU-tick retirement.
3. GPU bound: use GPU timestamps and Nsight to identify main scene, shadow cascades,
   reflections, mirror, occlusion and PCIe transfers. Preserve game rendering
   semantics, optimize barriers and uploads only when dependencies prove them redundant.
4. Shader/PSO stutter: measure cold/warm compilation stalls, reuse persistent pipeline
   caches and prioritize imminently needed work; do not drop necessary shaders.
5. Validate A/B in Release with identical scenes and no FG. Keep smaller changes
   separable and revert any correctness or frametime regression.

## Build and install
The stock package CI checks out upstream RyGT-Team/RyGT even when invoked in a fork.
Use the branch-local `PS4 Pro renderer validation` workflow (when fork Actions
are enabled), or run the normal Windows renderer build from this checkout with
the upstream pinned toolchain:
```powershell
. ./ci/setup-hosted-windows.ps1
& ./ci/build-windows.ps1 -Target Renderer -Flavor Release
```
Use a clean checkout and a matching 2026-12-03 package. Back up its
`libs/libSceVideoOut.prx` and replace only that file with the tested renderer artifact.
Preserve the original package/runtime and save data. Verify the build SHA and checksum.
The workflow uses the fork's exact commit, not the upstream default branch.

## PERF-SGT-902: exact readback range union and Release diagnostic overhead
Linear image readback tracks the written subranges of each 4 KiB guest page.
The old operation erased and reinserted intervals for every overlap, and linearly
walked all prior intervals for disjoint forward rows. This revision uses constant
cost forward/reverse end fast paths, a binary search for out-of-order rows, and
one consolidation of overlapping intervals. The exact union and all pitch-padding
gaps are preserved (no GPU writes, copy sizes, or required barriers are removed).
All six DIAG-GTS-411 page-marking atomic counters and their storage are now
compiled only in the diagnostics build, matching their existing report reader.

Host check:
```sh
g++ -O3 -std=c++20 -Wall -Wextra -Werror -I renderer \
    renderer/ryty_gpu/tests/page_download_ranges_test.cpp -o page_download_ranges_test
./page_download_ranges_test
./page_download_ranges_test --bench
```

512,000 randomized intervals were compared byte-for-byte against the original and
an independent 4 KiB bitset; gaps, zero/reversed ranges, adjacency, containment,
collisions and the high 64-bit address boundary were checked. Synthetic medians
from five 6.4-million-insert runs per mode on GCC 14.2 (nanoseconds per insert):

| 64 row pattern | Original | Optimized |
|---|---:|---:|
| Contiguous forward | 4.63 | 1.85 |
| Disjoint forward | 54.08 | 6.50 |
| Disjoint reverse | 24.62 | 20.68 |
| Disjoint permuted | 32.66 | 26.02 |

The exact timings are machine-dependent and only describe helper cost, not
game FPS. The Windows renderer build must validate integration. Initial CI
must finish before the follow-up build; concurrency now queues instead of
cancelling the first run.

## PERF-SGT-903: cheap exact recent GPU-write history
PERF-SGT-247's prefix-snapshot safety check avoids taking a GPU-authored
prefix from CPU memory. Keep the original 16 KiB page granularity for
writes up to 16 MiB, exact byte overlap for larger writers, 4-frame
lookback, 64-frame page pruning, and the existing mutex. A 64-entry
same-frame memo skips repeated multi-page stamps only when its complete
start page and covered end page prove the write is already recorded.
Every frame transition invalidates it (even backwards). Large writes
are stored as exact sorted unions per frame; the query binary-searches
these rather than scanning duplicate writes. The shader snapshot policy,
CPU protection, DropGathers, GPU synchronization and transfer bytes are
unchanged. Inputs are the existing valid guest buffer ranges.

Host checks: 200,000 randomized mixed writes (plus repeats, containment
and explicit boundary cases) and over 1,600,000 queries against the
original implementation, including backward frame changes, expiration,
the 16 MiB threshold, overlaps and gaps. Run with:
```sh
g++ -O3 -std=c++20 -Wall -Wextra -Werror -I renderer \
    renderer/ryty_gpu/tests/recent_gpu_writes_test.cpp -o recent_gpu_writes_test
./recent_gpu_writes_test --bench
```
A synthetic five-trial median, GCC 14.2, 160 frames x 512 writes per trial,
one positive and one negative read per write, CPU pinned, alternating
test order (nanoseconds per write + two queries, excluding the unchanged
mutex):

| Workload | Original | Optimized |
|---|---:|---:|
| Repeated 512 KiB | 259.58 | 31.70 |
| Disjoint single page | 35.34 | 28.67 |
| Repeated 24 MiB | 4957.39 | 36.79 |
| Disjoint 64 KiB | 28.06 | 24.45 |
| Mixed (one in eight repeated 512 KiB) | 37.73 | 16.40 |

Single-page timings varied between trials (including regressions on some
runs); the multi-page and large-range repeated-write gains were consistent.
These are isolated helper costs, not measured frame times or speedups in
GT7. ASan/UBSan and all three host tests pass. Full renderer build and
in-game correctness/performance still need validation. CI now groups by
exact commit SHA so a new revision does not replace an older pending
A/B build.

## PERF-SGT-904: exact dynamic descriptor command reuse (candidate)
Before this change the serial recorder always issued a new dynamic descriptor
bind even for an already bound set with identical offsets. Keep exact set
identity, offset count and the full ordered offset values (up to 32 inline),
under the existing layout / bind-point / resource-generation / command-epoch
invalidation policy. An oversized offset array always emits. A cache miss/new
allocation explicitly forgets the old binding before recording, even if its
numeric handle is recycled. Static sets and pushed descriptors invalidate
dynamic state; the parallel-worker capture path is unchanged. No Vulkan
barriers, descriptor writes, draw calls, shader settings or image quality
are removed. SHADGT_NATIVE_REUSE=0 disables all existing binding reuse.

Host regression: existing binding memo replay, 300,000 mixed dynamic/static/
pushed state transitions against an independent model, exact offset copies,
new-set handle recycling, and large-array fallback. A synthetic 10,000 identical
bind sequence is expected to issue a single command. This is a command-count
test, not a measured game FPS improvement. The candidate branch gets the
same Windows CI as the main performance branch; promote only after checks.

## PERF-SGT-905: descriptor table churn without tombstone rebuilds (candidate)
The kept descriptor hash table (PERF-GTS-376) is accessed under the binder /
parallel shared lock. Deletion formerly left tombstones; repeated churn could
rebuild or double the entire table despite unchanged live count. Repair the
affected circular probe chain locally on deletion instead. Only move a slot
whose home-to-current probe path crosses the hole; both 64-bit hash halves,
key/layout/set values, collision behavior, and <=50% live load are retained.
Growth is driven by live count, not deleted slots. This changes neither the
reverse index, cache admission/limit nor GPU-tick set/pool retirement.
A very long collision cluster can increase an individual erase cost; normal
128-bit XXH3 hashes should distribute well. CI exercises adversarial wraparound,
300,000 mixed churn operations against the original, full lookups, growth,
clear, and 40,000 reverse-index lifetime transitions. The synthetic benchmark
compares median erase+insert+lookup cycle time and full-table rebuilds under
fixed 4,000 / 8,000 / 64,000-live-set churn. No game FPS gain is assumed.

Candidate is built independently and inherits PERF-SGT-904. The main branch
remains at its last Windows-validated revision until candidates pass.

### PERF-SGT-906: tune live load ceiling after CI comparison
The first PERF-SGT-905 candidate (d5b3c35) passed all 300,000 churn and
40,000 reverse-index checks, plus ASan/UBSan. GitHub Actions run 49431116011
reported the following five-trial medians (ns/cycle, not real-game timing):

| Live sets | Original | 50% backshift | Original rebuilds | New rebuilds |
|---:|---:|---:|---:|---:|
| 4,000 | 53.83 | 30.77 | 57 | 0 |
| 8,000 | 60.19 | 62.04 | 29 | 0 |
| 64,000 | 109.01 | 100.54 | 4 | 0 |

The 8,000-item case had slightly higher median time, with only half as many
slots as the original churn-expanded table. Try a 7/16 live-load ceiling
(43.75%) to keep additional probe headroom, while still growing solely on
live count. At the renderer's 200,000 live-set limit this requires no more
slots than the original 50% threshold. The 8,000 and 64,000 cases may use
twice the slots of the initial backshift candidate; this is an explicit
CPU memory vs lookup latency tradeoff, not increased GPU allocation.
Keep the first candidate and compare against the original in the next CI.
