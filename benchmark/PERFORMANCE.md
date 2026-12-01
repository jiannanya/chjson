# Portable performance changes

The public API and C++17 requirement are unchanged. The changes use bounded loads,
unsigned integer arithmetic and standard library facilities; they require neither
CPU-specific flags nor padded input.

## December 2026 optimization round

The baseline is the header at `e8404796e3fb2578182fc2869c7b601991507e50`, the revision immediately before this round. Both binaries use the current benchmark source and the same C++17 Release flags. Measurements were made on an Apple M4 Max with Apple Clang 17. Each workload has five independent process pairs with alternating order and three timed runs per process.

The string scanner checks long ASCII runs in fixed-size blocks that the compiler can vectorize. UTF-8 validation groups adjacent scalars of the same width and falls back to individual validation at the first unclassified block. Plain object keys up to 31 bytes can consume their colon in the same scan. A shared read-only escape decoder copies the validated prefix once and reserves a tighter bound on decoded bytes. In-situ decoding skips newline searches in already validated string content while retaining source error positions.

Complete short scalar documents skip recursive dispatch. Number scanning handles short integer prefixes and decimal suffixes separately. Integer output writes groups of decimal digits into a bounded buffer. Compact and pretty scalar output bypass container traversal, short quoted strings use one append, and pretty indentation uses a bulk append. The parallel span splitter scans a single bulk copy in the document buffer. Single-document batches bypass thread-pool submission. Public parse and dump APIs, depth limits, number conversion backends, and the input ownership rules are preserved.

### Local throughput

Each entry is candidate throughput divided by baseline throughput. The complete report includes absolute speeds and every sample for all 30 workloads and 188 operation/workload combinations. [Machine-readable measurements](results/2026-12-01-arm64.json)

| Input | Parse DOM | In situ | Borrowed view | Owning view | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| small_object | 1.08× | 1.10× | 1.12× | 1.16× | 1.07× | 1.09× |
| objects | 1.02× | 1.04× | 1.05× | 1.07× | 1.02× | 1.05× |
| integers | 1.13× | 1.16× | 1.21× | 1.13× | 1.22× | 1.20× |
| floats | 1.09× | 1.11× | 1.12× | 1.09× | 1.06× | 1.08× |
| strings | 1.48× | 1.48× | 1.65× | 1.46× | 1.71× | 1.73× |
| dense_escapes | 1.72× | 1.71× | 1.56× | 1.51× | 3.15× | 3.16× |
| utf8_strings | 4.06× | 4.07× | 4.41× | 3.50× | 1.72× | 1.73× |
| mixed_utf8 | 1.50× | 1.50× | 1.46× | 1.41× | 1.69× | 1.74× |
| mixed_numbers | 1.13× | 1.14× | 1.15× | 1.13× | 1.20× | 1.16× |
| mixed_records | 1.00× | 1.02× | 1.12× | 1.09× | 0.98× | 1.01× |
| mt_objects_8m | 1.18× | 1.23× | 1.29× | 1.34× | 1.12× | 1.61× |

Across the 188 cells, the median throughput ratio was **1.23×** and the equal-weight geometric mean was **1.34×**. The process medians favored the candidate in 185 cells. The host was shared during the measurements. We repeated all 3 cells where either the ratio of medians or the median of five paired ratios was below 1.00, using 21 alternating pairs per operation. The lowest follow-up paired median was 1.007× for `mixed_records` / `parse(dom)`. The JSON includes all primary and follow-up samples.

Two archived JSON reports from this repository added file-based coverage. Eleven alternating pairs per operation across both files gave median ratios of 0.99× to 1.08×. For a one-document batch, five independent samples of 20,000 calls gave a median of 4,953 ns/call on the baseline and 89 ns/call on the candidate.

An additional 11 independent process pairs isolated the empty-container workload, which varied widely during tuning. The borrowed-view parser won 8 of the 11 pairs. Its median paired ratio was 1.065×.

A longer file comparison used 31 pairs of 90 iterations per operation. Median ratios ranged from 0.996× to 1.069×. The weakest result was 2026-10-13-arm64-followup.json / `dump(dom)`. Small differences on these files should be interpreted alongside both sets of raw pairs.

### Stopping point

Doubling the ASCII and UTF-8 block widths gave a median of 0.989× relative to the retained implementation. The slowest cell was `utf8_strings` / `parse(in_situ)` at 0.536×.
Moving read-only escape decoding into one non-templated routine gave a median of 0.998× relative to the retained implementation. The slowest cell was `dense_escapes` / `parse(view_reuse)` at 0.597×.
Scanning indentation in larger words improved parsing the archived files while slowing compact-object and mixed-record paths. Accepting whitespace in the short-key probe also improved some mixed records at a cost to other container inputs.
Trials with unconditional word probes for short integers and a different floating-point converter also produced workload-specific losses. The retained implementation uses the existing floating-point backends.

The native Release benchmark executable grew from 258,248 to 259,520 bytes (+0.49%). The binary contains the benchmark and all exercised library modes. Individual applications instantiate a different set of functions.

### Storage and correctness

For the 2,000-string dense-escape payload with string length parameter 64, both read-only modes used **432,000 arena bytes**, down from **816,000**. The same check on sparse escapes went from 204,000 to 190,000 bytes. These counts describe live arena storage. Process RSS depends on the allocator and the rest of the application.

All seven CTest targets passed on native ARM64 Release, ARM64 ASan + UBSan, x86_64 Release under Rosetta, and ARM64 Release with optional chfloat revision `80bd502`. The configurations exercise allocation failure injection, disabled caches, the internal allocator, strtod, low MT thresholds and disabled RTTI. The primary throughput matrix uses the checkout's default floating-point backend without optional chfloat headers. The JSON includes a separate numeric throughput comparison with the same `80bd502` backend on both sides.

Two deterministic differential corpora contained 60,000 inputs each. Across five parse APIs, both revisions produced the same error codes, offsets, line/column numbers, and serialized-output digests. The corpora cover structured documents, short roots, truncation, malformed tokens, depth limits, trailing data and prefix parsing.

The repository also references optional chfloat revision `c504782`. When explicitly supplied, this dependency returns an incorrect double for some long mantissas, including `0.1333333333333333333`. Both the unmodified baseline and the candidate failed the same five configurations on the existing long-number test. Calling that version of chfloat directly reproduced the discrepancy. These runs are separate from the four passing builds above.

### Reproduce this round

```sh
mkdir -p build/dec-base/include/chjson
git show e8404796:include/chjson/chjson.hpp > build/dec-base/include/chjson/chjson.hpp
cmake -S . -B build/dec-check -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/dec-base/include"
cmake --build build/dec-check --config Release --parallel
ctest --test-dir build/dec-check -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/dec-check/chjson_baseline_bench \
  --candidate build/dec-check/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/dec-check/throughput.json
```

Use the executables under `Release` with a multi-configuration generator. The measurements apply to the listed hardware, toolchain and inputs.

## October 2026 optimization rounds

- Number scanning and integer conversion share a pass. Long integer runs combine
  eight digits at a time and check the signed range after validation; oversized
  integers retain their original tokens. A bounded scalar path handles input
  tails of up to eight bytes, including floats and exponents, without setting up
  word scanning or rescanning a float token. Eager/lazy variants keep numeric
  scratch state outside recursive value dispatch; read-only floats remain lazy.
- Read-only string sizing consumes consecutive escapes together, avoiding repeated
  calls to the ordinary-text/UTF-8 scanner between adjacent backslashes. In-place
  decoding also groups adjacent escapes while retaining source-position tracking
  before writing decoded newlines.
- String scanning uses a 256-byte constant table for scalar classification and
  pairs bounded eight-byte iterations after the first plain word. Compiler inline
  controls keep the small scanner in its caller and isolate parser scratch state
  and error diagnostics from container loops; unsupported compilers use normal
  C++ `inline`. Borrowed-view object string values bypass recursive type dispatch
  while retaining the depth limit and error precedence. Empty borrowed-view
  containers return their empty metadata directly after the same depth check.
- Dense escape runs use a 256-byte stack buffer to batch output appends. Sparse
  escapes retain direct copying of ordinary spans.
- Compact dumping resumes at the first unhandled root member/element when a nested
  value ends the shallow path. It retains the already-written prefix. Scalar roots
  bypass the traversal stack, whose unused frames no longer need initialization.
- Known arena resources can grow the last allocation in place even without RTTI.
- Big-endian scanners use exact masks to prevent cross-byte borrow/carry from
  reporting a match before its actual position. The flat-array sizing pass stops
  at the end of an unpadded input instead of reading an extra byte.

## Reproduce

Both executables must use the current benchmark source, compiler and flags. The
baseline header for this comparison is commit
`2a3f73d8c5585ddeb11e2041d8549d28f0c31bec`.

```sh
mkdir -p build/perf-baseline/include/chjson
git show 2a3f73d:include/chjson/chjson.hpp > build/perf-baseline/include/chjson/chjson.hpp
cmake -S . -B build/perf -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_BENCHMARKS=ON -DCHJSON_BUILD_CONFIG_TESTS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/perf-baseline/include"
cmake --build build/perf --config Release --parallel
ctest --test-dir build/perf -C Release --output-on-failure
python3 benchmark/compare_baseline.py \
  --baseline build/perf/chjson_baseline_bench --candidate build/perf/chjson_bench \
  --runs 5 --samples 3 --extended --short-scalars --output build/perf/results.json
```

On multi-configuration generators, use the executables under `build/perf/Release`.
For a separate no-RTTI comparison, configure another build with
`-DCMAKE_CXX_FLAGS=-fno-rtti` (GCC/Clang) or `/GR-` (MSVC), using the same flag for
both baseline and candidate. CPU affinity is optional and supported only where the
operating system exposes the corresponding facility.

## Validation scope

The regression suite covers all five parse modes, exact integer limits, raw float
tokens, UTF-8 validation, error locations, document ownership, allocation failures,
deep/parallel dumps, every escape byte and output-buffer boundary. The additional
endian tests execute both digit-conversion branches and the production big-endian
mask branches on any host. Unpadded heap inputs exercise scanner bounds under ASan. The short-number
regressions compare 7,381 strings drawn from a numeric grammar alphabet against
the general parser, plus signed values, boundary lengths, raw-token reuse and
prefix parsing. Adjacent-escape tests cover every truncation point in strings
mixing ordinary text, simple escapes, Unicode escapes, surrogate pairs and UTF-8.

The CI workflow configures Windows/MSVC, Linux/GCC and Clang, macOS/Clang, Linux
32-bit, and ASan/UBSan builds. A configured CI matrix is not evidence of completed
remote runs; local validation and measured results are recorded below.

Local validation on Apple M4 Max / macOS with Apple Clang 17.0.0:

| Build | Result |
| --- | --- |
| ARM64 Release | 7/7 CTest targets passed |
| ARM64 ASan + UBSan (`-O2 -gline-tables-only`) | 7/7 passed |
| x86_64 Release, executed through Rosetta | 7/7 passed |

Each group includes default parsing, allocation-failure injection, disabled caches,
internal allocator, `strtod` fallback, low MT thresholds and disabled RTTI. The x86_64
run validates a separately compiled architecture but is not a native x86 performance
measurement. Windows, Linux, 32-bit and a physical big-endian host were not executed
locally.

## Measured results (2026-10-13, follow-up)

Apple M4 Max, macOS ARM64, Apple Clang 17.0.0 / libc++, `-O3 -DNDEBUG
-std=gnu++17 -arch arm64`. Both binaries use identical flags and benchmark source.
Each full-matrix result is the median of three process samples, each using five
timed runs; baseline/candidate process order alternates. No affinity was applied.
[Follow-up machine-readable results](results/2026-10-13-arm64-followup.json) include
all 27 workloads against both the original and previous-round headers, absolute
throughput, every process sample, arena sizes, arguments, and source/binary hashes.
The [first-round results](results/2026-10-13-arm64.json) remain available separately.

Ratios below are candidate throughput / baseline throughput: **higher is faster**.
`parse(in_situ)` and the two read-only modes reuse a document; `dump(reuse)` reuses
its output buffer. Other modes construct their results on each iteration.

### Against the original header

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| scalar | 1.06x | 1.13x | 1.20x | 1.14x | 8.54x | 10.63x |
| small_object | 1.04x | 1.06x | 1.02x | 1.07x | 0.95x | 0.98x |
| objects | 1.06x | 1.11x | 1.03x | 1.07x | 1.00x | 0.98x |
| integers | 1.08x | 1.13x | 1.08x | 1.07x | 0.96x | 1.03x |
| floats | 1.00x | 0.98x | 1.01x | 1.03x | 0.97x | 0.98x |
| empty_containers | 1.04x | 1.05x | 1.09x | 1.00x | 0.99x | 0.99x |
| strings | 1.02x | 1.04x | 1.06x | 1.00x | 0.97x | 0.95x |
| large_objects | 1.07x | 1.09x | 1.11x | 1.14x | 0.99x | 0.98x |
| escaped_strings | 1.06x | 1.06x | 1.06x | 1.04x | 0.97x | 0.97x |
| dense_escapes | 1.17x | 1.17x | 1.32x | 1.30x | 1.75x | 1.70x |
| utf8_strings | 0.94x | 0.92x | 1.16x | 1.03x | 0.98x | 0.95x |
| mt_objects_2m | 1.02x | 1.09x | 1.09x | 1.11x | 0.99x | 0.99x |
| mt_objects_8m | 1.00x | 1.09x | 1.11x | 1.11x | 1.01x | 0.99x |
| long_integers | 1.80x | 1.81x | 1.84x | 1.74x | 0.95x | 0.94x |
| late_nested_array | 1.05x | 1.04x | 1.00x | 1.08x | 2.02x | 2.03x |
| late_nested_object | 0.98x | 0.98x | 0.93x | 1.00x | 1.98x | 2.00x |
| scalar_zero | 1.05x | 1.07x | 1.16x | 1.11x | 9.17x | 12.58x |
| scalar_negative | 1.16x | 1.16x | 1.23x | 1.20x | 7.98x | 10.35x |
| scalar_seven_digits | 1.24x | 1.23x | 1.32x | 1.27x | 7.68x | 9.72x |
| scalar_eight_digits | 1.28x | 1.22x | 1.38x | 1.26x | 8.20x | 10.86x |
| scalar_nine_digits | 1.27x | 1.35x | 1.36x | 1.21x | 8.23x | 10.78x |
| scalar_float | 1.03x | 1.05x | 1.07x | 1.00x | 10.23x | 14.17x |
| scalar_exponent | 1.04x | 1.11x | 1.07x | 1.03x | 9.54x | 12.72x |
| scalar_true | 0.95x | 1.20x | 1.26x | 1.18x | 10.42x | 14.64x |
| scalar_null | 1.01x | 1.26x | 1.35x | 1.15x | 10.53x | 14.79x |
| scalar_string | 1.00x | 1.06x | 1.08x | 1.04x | 7.15x | 8.56x |
| scalar_escaped | 0.97x | 1.04x | 1.06x | 1.02x | 5.41x | 6.18x |

The previously regressed `scalar` workload (`123`) now improves by 6% in DOM,
13% in situ and 14–20% in the read-only modes relative to the original header.
Dense-escape read-only parsing improves by 30–32%. The short-scalar extension
covers zero, signed integers, the seven/eight/nine-digit boundaries, decimals,
exponents, literals and ordinary/escaped strings; its read-only ratios are all
at least 1.00x in this run.

The earlier major gains remain: long-integer parsing is 1.73–1.84x, dense-escape
serialization is 1.70–1.75x, and serialization with late nesting is about 2.00x.
Empty-container borrowed-view parsing is 1.09x after bypassing recursive dispatch
for adjacent `[]` and `{}` while preserving the depth check.

### Against the previous optimization round

Both headers were rebuilt with the current benchmark source and identical flags.
The previous-round header SHA-256 is
`ff6363a73644c38795419e5ec3cd3662a9916e983506def9929c5722e527ee72`.
The full raw report also includes the 11 extra short-scalar workloads.

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| scalar | 1.11x | 1.17x | 1.37x | 1.27x | 1.02x | 1.02x |
| small_object | 1.03x | 1.05x | 0.99x | 1.06x | 1.01x | 1.00x |
| objects | 1.08x | 1.08x | 1.01x | 1.05x | 1.02x | 0.99x |
| integers | 1.19x | 1.16x | 1.17x | 1.15x | 0.99x | 0.97x |
| floats | 0.95x | 0.96x | 0.94x | 0.96x | 0.99x | 1.00x |
| empty_containers | 1.04x | 1.04x | 1.09x | 0.98x | 1.00x | 1.01x |
| strings | 1.02x | 1.07x | 1.06x | 1.00x | 0.96x | 0.95x |
| large_objects | 1.04x | 1.03x | 1.13x | 1.12x | 1.00x | 1.00x |
| escaped_strings | 1.06x | 1.07x | 1.04x | 1.03x | 0.98x | 0.98x |
| dense_escapes | 1.06x | 1.04x | 1.17x | 1.14x | 1.00x | 0.99x |
| utf8_strings | 1.10x | 0.82x | 1.02x | 1.02x | 0.97x | 0.97x |
| mt_objects_2m | 0.99x | 1.07x | 1.11x | 1.14x | 0.99x | 0.99x |
| mt_objects_8m | 1.00x | 1.06x | 1.13x | 1.13x | 1.04x | 0.99x |
| long_integers | 1.07x | 1.08x | 1.07x | 1.07x | 0.97x | 0.96x |
| late_nested_array | 1.06x | 1.07x | 1.01x | 1.06x | 0.98x | 1.01x |
| late_nested_object | 1.01x | 0.99x | 0.99x | 1.01x | 0.99x | 1.00x |

Relative to that round, the original short scalar gains 11% in DOM and 27–37%
in read-only parsing; dense-escape read-only parsing gains 14–17%. Long integers
gain another 7–8%. Dense-escape and late-nesting serialization retain approximately
the previous throughput.

### Variability and remaining tradeoffs

These are measurements on a shared workstation. The full matrix includes smaller
regressions: for example `scalar_true` DOM is 0.95x and `scalar_escaped` DOM is
0.97x against the original. Some ordinary dump workloads measure 0.94–0.98x.
Against the previous round, float parsing measures 0.94–0.96x and UTF-8 in-situ
parsing measures 0.82x. All of these results are retained in the report; the data
supports the targeted scalar/escape improvements and the large existing gains,
but does not establish a speedup for every workload or compiler.

UTF-8 and late-nested-object parsing showed substantial variation between process
samples, so both were repeated against the original header with **nine** process
pairs and five timed runs per process. The original three-sample matrix and this
additional measurement are both recorded:

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| utf8_strings | 1.05x | 1.00x | 0.96x | 1.00x | 0.96x | 0.97x |
| late_nested_object | 0.98x | 0.98x | 0.98x | 1.03x | 1.97x | 1.98x |

Recheck on the target compiler, hardware and payloads before treating differences
of a few percent as stable. The portability validation scope is listed above;
these throughput ratios apply only to the local ARM64 build.

### RTTI disabled

The same original-header comparison with `-fno-rtti` on both binaries:

| Workload | Parse DOM ratio | Cold arena committed, before | After |
| --- | ---: | ---: | ---: |
| objects | 1.11x | 1,310,805 | 436,935 |
| integers | 1.12x | 480,000 | 480,000 |
| empty_containers | 0.99x | 1,680,021 | 1,680,021 |

The object workload still commits 67% less arena storage because growth can reuse
the last arena allocation without RTTI. Default-configuration arena figures are
unchanged across the measured cases. These storage counters are not process RSS.
