# Portable performance changes

The public API and C++17 requirement are unchanged. The changes use bounded loads,
unsigned integer arithmetic and standard library facilities; they require neither
CPU-specific flags nor padded input.

## December 2, 2026 arena statistics and document reset

The public header in this round has SHA-256 `a8adf8962c7a4a57375dfcbde87807232dbeb12a43005d5724d277663f03d962`. Its baseline is `62ce79723d73796ba49d6b0cf783e1982e996bc4dfd3e0d4a4e0470905cbd741`, the default retained after the short-string follow-up. A document memory snapshot now accumulates committed and used bytes together while walking the arena blocks once. The two counters follow the field order in each block header. The allocator needs no extra counters or per-allocation updates. A document reset releases worker resources and destroys the arena directly, skipping the pass that marks blocks reusable during a clear.

| Release configuration | Snapshot, 4 blocks | Snapshot, 12 blocks | Snapshot, 20 blocks | Reset, 4 live blocks | Reset, 8 live blocks | Reset, 12 live blocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| ARM64 | 1.333× | 1.826× | 1.825× | 1.040× | 1.047× | 1.030× |
| x86_64 under Rosetta 2 | 1.239× | 1.523× | 1.965× | 1.047× | 1.087× | 1.093× |
| ARM64 with chfloat | 1.334× | 1.606× | 1.797× | 1.033× | 1.017× | 1.029× |

Each entry is the median paired speedup from 18 balanced fresh-process comparisons on a shared Apple M4 Max. A second copy of the baseline measurement provided a timing control. There were 102 lifecycle cases per build, including empty arenas, partially consumed snapshots, retained empty blocks, and resets after a clear. Every primary median below baseline received 36 further measurements, along with full-snapshot and reset guards. Static callers reading only used bytes, committed bytes or input capacity generated the same instructions before and after the change on all three builds. [Raw timings, source for the lifecycle benchmarks and reconstruction patch](results/2026-12-02-arena-lifecycle.json)

For resets after a prior clear on ARM64 with chfloat, the 8- and 12-block repeat medians were 0.997× and 0.999×. The candidate took longer in 20/36 and 18/36 comparisons respectively. For the weaker single-field readings, separately built dedicated reader executables matched the baseline machine-code section for each tested field and configuration. Shared-host timing still fluctuated between repeated executions of identical code.

All three Release builds ran the standard driver with 32 workloads, 200 throughput cells, three alternating process pairs and three timed repetitions. Their benchmark machine-code sections (`__TEXT,__text`) matched the respective baseline byte-for-byte. In 27 additional native process triples the short-string reuse ratio was 0.996×, with a 0.997× same-binary control. Reusing output for the late nested object gave 1.012×, with a 1.012× control. The existing limitations of those writers remain.

The change passed all seven CTest targets in native Release, ASan/UBSan, Rosetta and ARM64 with chfloat. Regression coverage includes a live block between two unused reserved blocks, releasing a parsed document's parallel storage and parsing another input into it. A separate deterministic sequence exercised 100,000 operations and checked both documents after every operation. Usage and capacity matched the individual arena counters, and the complete sequence matched the baseline digest on all three numeric builds.

Other trials removed the preliminary sizing pass from explicit parallel dumps, skipped the thread pool for single-item containers, grouped short-string bytes, and maintained an eager committed-byte count. Faster parallel array dumps came with slower scalar cases in separate-process checks. Eager accounting reduced native owning-view throughput for a Boolean scalar to 0.73×. Counting the first and last arena blocks separately helped some multi-block snapshots but slowed static reads from a single block. The shipped reduction keeps the individual-field readers intact.

The following commands reconstruct this round's baseline from the shipped header and run the snapshot comparison. Use the reconstructed header when reproducing the earlier December 2 sections below.

```sh
mkdir -p build/lifecycle/base/include/chjson
cp include/chjson/chjson.hpp build/lifecycle/base/include/chjson/
python3 -c 'import json,sys; sys.stdout.write(json.load(open("benchmark/results/2026-12-02-arena-lifecycle.json"))["reverse_patch_from_shipped"])' | patch -s -p1 -d build/lifecycle/base
python3 -c 'import json,pathlib; r=json.load(open("benchmark/results/2026-12-02-arena-lifecycle.json")); pathlib.Path("build/lifecycle/static.cpp").write_text(r["reproduction"]["static.cpp"])'
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/lifecycle/base/include build/lifecycle/static.cpp -o build/lifecycle/before
c++ -std=gnu++17 -O3 -DNDEBUG -Iinclude build/lifecycle/static.cpp -o build/lifecycle/after
build/lifecycle/before 12 0 0 180000
build/lifecycle/after 12 0 0 180000
```

## December 2, 2026 follow-up on short strings and late nested objects

At the end of this follow-up, the public header was byte-for-byte identical to the version that entered it (SHA-256 `62ce79723d73796ba49d6b0cf783e1982e996bc4dfd3e0d4a4e0470905cbd741`). The two reported output bottlenecks can both be accelerated. Each candidate also slowed another workload in repeated measurements, so none qualified for the default build. The preceding round's numeric-array, parsing and parallel-memory improvements are still present. Its two reported output regressions remain open in the default build.

The broad candidate scans and copies plain spans during in-situ escape decoding, batches adjacent escapes, reduces arena allocation overhead, and writes consecutive plain string members of a wide object into a bounded buffer. A control byte or nested member returns control to the general writer at the correct separator. The following ratios compare the **experimental patch** with the version entering this follow-up. The mean gives equal weight to each of the 200 workload/operation combinations.

| Release configuration, Apple M4 Max | Short string, reused output | Late nested object, reused output | Geometric mean |
| --- | ---: | ---: | ---: |
| Native ARM64 | 1.152× | 3.263× | 1.065× |
| x86_64 under Rosetta 2 | 1.126× | 3.253× | 1.071× |
| Native ARM64 with chfloat | 1.390× | 3.276× | 1.064× |

In independent native processes timing just the selected operation, the two target ratios were 1.160× and 3.150×. Against the earlier `b8ecc87e…` baseline, the broad candidate's full native matrix gave 1.235× and 3.195× for the targets and 1.114× overall. The independent checks also reproduced losses. Values in the final column compare two measurements of the same previous executable in the same rounds.

| Change evaluated independently | Configuration and operation | Candidate / previous, separate processes | Previous / previous |
| --- | --- | ---: | ---: |
| Broad candidate | Native, mixed UTF-8, reused output | 0.959× | 0.993× |
| Broad candidate | Native, mixed records, DOM parse | 0.967× | 1.000× |
| Broad candidate | Rosetta, empty containers, DOM parse | 0.898× | 0.996× |
| Short quote encoder and wide root-object prefix only | Native, escaped short string, fresh output | 0.956× | 1.000× |
| Wide root-object prefix alone | Native, integer array, reused output | 0.964× | 1.005× |
| Wide root-object prefix, short quote table and dense-escape writer | Rosetta, null scalar, reused output | 0.892× | 0.999× |

The broad candidate improved sparse escaped-string in-situ parsing by 7.5% in the independent native check. Its empty-container DOM parse lost to the previous Rosetta build in all 15 independent CPU-time rounds. Moving the optimization into the short encoder recovered some unrelated scalar output performance, but fresh escaped short strings still lost in 13 of 15 native process rounds. Even the isolated object-prefix change lost integer-array output throughput in 19 of 20 independent native rounds. These changes affect the generated code of a header-only library. The timings establish the executable-level effect on this machine. They do not identify instruction layout as its cause.

**Verification.** Each of the three configurations exercised 32 workloads and 200 distinct operations. For the broad candidate, five rotated fresh-process rounds used three timed repetitions per executable. Every primary cell below either baseline went through an in-process wall-time check, followed by process-CPU-time and separate-process checks for selected losses. All comparisons included a second previous-build measurement. The results file records the ordering method, iteration counts and all raw rates. Five repository JSON files provided another 30 native workload/operation pairs. The native supplemental cases covered four batch sizes, a late error with and without newlines, and an array of 2.4 million floating-point numbers. Across 32 workloads and three configurations the broad candidate did not increase any reported arena, input-buffer or parallel-storage counter versus the previous version.

Both the default header and the broad candidate passed all seven CTest targets under native Release, ASan/UBSan, Rosetta and ARM64 with chfloat. Five parser entry points matched the original baseline on output and error locations across 210,240 differential inputs. Each of the three numeric configurations also matched 2,000,000 integer outputs and 600,000 decimal inputs across four rounding modes. After restoring the default, the repository comparison driver ran the complete matrix again with its original iteration counts and three process pairs per configuration.

The patch applies to the archived 62ce7972 baseline reconstructed above. Its resulting SHA-256 is `614abd84b3d9c92980c68d283243c7f827c0d960e82ac0a38bdcefdb90671cff`. To reproduce its native comparison without changing the checkout's header, build both benchmark executables against separate include directories. [Experimental patch](results/2026-12-02-chjson-candidate.patch) · [Full matrices, repeat measurements and header hashes](results/2026-12-02-chjson-regression-followup.json)

```sh
mkdir -p build/repro-followup/include/chjson
cp build/lifecycle/base/include/chjson/chjson.hpp build/repro-followup/include/chjson/
patch -s -p1 -d build/repro-followup < benchmark/results/2026-12-02-chjson-candidate.patch
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/lifecycle/base/include benchmark/benchmark_main.cpp -o build/repro-followup/previous
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/repro-followup/include benchmark/benchmark_main.cpp -o build/repro-followup/candidate
python3 benchmark/compare_baseline.py --baseline build/repro-followup/previous \
  --candidate build/repro-followup/candidate --extended --short-scalars --runs 3 \
  --samples 5 --output build/repro-followup/comparison.json
```

## December 2, 2026 incremental measurements

The baseline is the final header from the December 1 follow-up (SHA-256 `b8ecc87ed7c90504450fbbe4cc6402649c6da0920d81488cce4480dc2042f131`). On the shared Apple M4 Max, the equal-weight geometric mean across 32 workloads and 200 operations was **1.046×**. The median was **1.006×** and 120 cells measured at or above baseline. Each cell uses the median of five alternating Release process pairs, with three timed runs per executable. A value above one indicates higher throughput. [Paired readings, memory measurements and header hashes](results/2026-12-02-arm64.json)

| Numeric array | Compact dump | Compact dump, reused output |
| --- | ---: | ---: |
| integers | 1.372× | 1.385× |
| long_integers | 1.071× | 1.105× |
| floats | 1.985× | 2.103× |
| mixed_numbers | 1.827× | 1.915× |

| Workload | DOM parse | Owning view, reused document |
| --- | ---: | ---: |
| objects | 1.002× | 1.145× |
| mixed_records | 1.006× | 1.092× |
| late_nested_object | 0.965× | 1.245× |
| mt_objects_2m | 1.020× | 1.013× |
| mt_objects_8m | 1.033× | 1.053× |

The read-only string parser sizes pairs of adjacent Unicode escapes together, then validates each code point during decoding. On the Unicode-escape workload, the borrowed and owning views measured 1.228× and 1.266×. The parser reads the first eight digits of a long integer together. It switches back to scalar reads for short runs and resumes whole-word loads when long tokens recur. The long-integer array measured 1.263× for DOM parsing and 1.258× for owning-view reuse. The array writer emits decimal digits in groups and preserves the original spelling of raw number tokens. Owning views copy plain strings into available arena space directly. Parallel parsing sizes its initial worker buffers from the spans already found by the splitter. Large slices use a 16 KiB granularity within their previous per-worker budget to reduce the number of partially occupied pages. Parallel dumping reserves the combined output size after the worker strings are ready. For the 8 MiB workload with four workers, fresh compact output measured 1.643× for the arena DOM and 1.435× for the legacy DOM. Reusing the destination measured 1.210× and 1.163× respectively.

| Objects workload | Cold parallel capacity, bytes | Peak RSS, parse only | Peak RSS, parse then four-worker compact dump |
| --- | ---: | ---: | ---: |
| 2 MiB | 6,365,440 → 2,883,584 | 6.44 → 6.27 MiB | 14.95 → 12.30 MiB |
| 8 MiB | 16,777,216 → 10,747,904 | 19.27 → 19.28 MiB | 56.83 → 44.66 MiB |

Peak RSS is the median of 11 independent processes per build and includes input generation. The cold capacity is the document's allocated parallel storage. The release benchmark executable occupied 278,200 bytes before and 278,768 bytes after the change.

### Regression and stopping checks

The lowest primary cell was `scalar_string` / `dump(reuse)` at 0.894×. Both order-paired medians and separate process medians were checked. The 92 cells below baseline by either calculation received 31 warm alternating pairs in a separate driver. Their lowest result was 0.962× for `scalar_float` / `parse(in_situ)`. A longer 41-pair check of every recheck below 0.98 and selected scalar and object operations had a minimum of 0.957× for `scalar_string` / `dump(reuse)`. The four archived JSON inputs measured 0.961–1.153× across 24 operations. The secondary 52-cell comparisons measured 1.099× under Rosetta x86_64 and 1.102× on ARM64 with chfloat.

For each selected operation, 15 further comparisons rotated one candidate process and two baseline processes to estimate run-to-run variation. The lowest selected cell in that check was 0.906× for `late_nested_object` / `dump(reuse)`. For serializing individual JSON values into new strings, the ratios were zero 1.400×, true 2.891×, null 1.215×, exponent 1.090×. No secondary cell fell below 0.95× and no supplemental case fell below 0.97× in their paired medians.

Extending the new integer writer to scalar appends slowed short scalar output, so the final change uses it only for numeric arrays. Key lookup variants accelerated selected key widths but slowed other widths or early hits. An alternative floating-point parser changed the exception flags or `errno` in 47,339 of 800,000 comparisons. Grouping the split spans more tightly cut throughput on the large object parse. An intermediate iteration measured 1.027× on the same matrix and 0.872× on a longer check of borrowed empty containers. A subsequent iteration measured 1.028× overall, but fresh-process checks found that returning zero and null still cost more than the baseline. Moving string and container handling out of the numeric and literal paths addressed this cost. The process-level rechecks are included in the data. Later experiments compared a single escape or four escapes per sizing step with the retained pair. The 768-byte numeric output buffer requires 256 extra stack bytes per call and showed mixed timing results across builds. The accepted implementation keeps the original 512-byte buffer. A two-block check for 17–32 byte strings improved plain text, but an escape at the final byte of a 17-byte value reduced throughput by 8.3% against the retained header. A four-word escape scan improved the medium-width cases and gave 0.952× baseline when returning a short plain string. Neither scan was retained. The individual readings are in the data. These trials and the remaining slower measurements bound the performance conclusion to the tested configurations.

All seven CTest targets passed in native Release, ASan/UBSan, Rosetta x86_64 and ARM64 with chfloat. Five parsing APIs produced matching output signatures and error locations across 159,480 differential inputs, including byte mutations in consecutive Unicode escapes and arrays with changing integer widths. On each of the three numeric builds, 2,000,000 integer outputs matched `std::to_chars` and 600,000 decimal values matched the configured backend bit-for-bit across four rounding modes. A further 800,000 decimal inputs produced matching double bits, exception flags and errno on native ARM64 in both the DOM and owning-view APIs. Regression tests cover integer-width boundaries, raw-token lengths, uneven nested objects, owned string lifetimes, prefixed parallel output and a zero parallelization threshold on empty containers.

To reproduce the primary comparison in this checkout, the saved baseline header is in `build/dec2/base/chjson/chjson.hpp`. Its Git blob is `7b87ee05b4bb2e2b500df94230c7510b12703f1e`. The result file includes a reverse patch for reproducing that baseline from the candidate on another checkout. The commands below reconstruct and verify it in a fresh build directory.

```sh
mkdir -p build/dec2/reproduce-base/chjson
cp build/lifecycle/base/include/chjson/chjson.hpp build/dec2/reproduce-base/chjson/chjson.hpp
python3 -c 'import json,sys; sys.stdout.write(json.load(open("benchmark/results/2026-12-02-arm64.json"))["baseline"]["reverse_patch_from_candidate"])' | patch -s -p1 -d build/dec2/reproduce-base
python3 -c 'import hashlib,json,pathlib; p=pathlib.Path("build/dec2/reproduce-base/chjson/chjson.hpp"); assert hashlib.sha256(p.read_bytes()).hexdigest()==json.load(open("benchmark/results/2026-12-02-arm64.json"))["baseline"]["header_sha256"]'
cmake -S . -B build/dec2/reproduce -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/dec2/reproduce-base"
cmake --build build/dec2/reproduce --config Release --parallel
ctest --test-dir build/dec2/reproduce -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/dec2/reproduce/chjson_baseline_bench \
  --candidate build/dec2/reproduce/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/dec2/reproduce/throughput.json
```

## December 2026 follow-up

The baseline is `237bfcdb840912bdcc762ad6192e30b061c431b8`. Both executables use the same benchmark source and C++17 Release flags. The primary measurements used a shared Apple M4 Max host, macOS 26.1 and Apple Clang 17. Each of the 32 workloads ran in five process pairs with alternating order and three timed runs per process. Each cell below is the median of the five paired throughput ratios. Across the 200 cells the equal-weight geometric mean was **1.172×**, the median was **1.029×**, and 158 cells measured at or above baseline. [All paired samples, storage counts and binary hashes](results/2026-12-01-arm64-followup.json)

| Input | DOM parse | In situ reuse | Borrowed view reuse | Owning view reuse | Compact dump | Compact dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| integers | 1.95× | 1.92× | 1.95× | 2.39× | 2.50× | 2.68× |
| long_integers | 1.23× | 1.23× | 1.23× | 1.36× | 1.89× | 1.89× |
| floats | 1.24× | 1.23× | 1.26× | 1.23× | 1.94× | 2.01× |
| bmp_strings | 13.91× | 14.72× | 16.89× | 12.75× | 1.21× | 1.15× |
| unicode_escapes | 1.24× | 1.27× | 1.17× | 1.17× | 1.10× | 1.16× |
| mixed_utf8 | 1.40× | 1.40× | 1.48× | 1.43× | 1.14× | 1.12× |
| empty_containers | 0.99× | 0.97× | 1.01× | 1.02× | 1.20× | 1.26× |
| mixed_records | 1.02× | 1.00× | 0.98× | 1.01× | 1.06× | 1.06× |
| scalar_seven_digits | 0.99× | 1.00× | 1.03× | 1.02× | 1.07× | 1.04× |
| scalar_exponent | 1.59× | 0.99× | 1.07× | 0.99× | 2.09× | 0.92× |

Integer arrays now fill reserved slots directly. Numeric-array serialization batches digits, raw tokens and separators in a bounded buffer. Object keys and long string arrays need fewer appends. Plain quoted strings of 17–32 bytes are emitted in one append with two bounded 16-byte copies. Short quoted roots construct the returned string directly from the encoded bytes. Short numeric tokens use bounded copies for both stable storage and the conversion scratch buffer. Arena resets visit the blocks reached by the last allocation. Short, exactly representable decimal roots can skip the general floating-point converter. For plain fractions whose final digit already proves inexactness, the parser goes directly to the configured converter. Validation of long runs of three-byte UTF-8 now handles the special second-byte bounds for E0 and ED in groups. The `bmp_strings` generator deliberately alternates those leads. The mixed UTF-8 row includes several byte widths and is a better reference for heterogeneous text.

### Checks on weaker results

For the 44 cells below baseline under either primary median calculation, a second driver ran one benchmark operation at a time, alternating two separately compiled libraries in the same process for 31 pairs. The lowest paired median in this check was **0.966×** for `scalar_float` / `parse(owning_view_reuse)` (primary **0.984×**). The primary run and isolated recheck both remain in the data. On three archived JSON files, 17 pairs for each of six operations gave medians of 0.984–1.119×. A separate 11-pair release-process comparison of 16 decimal roots gave 1.067–1.585× for DOM parsing, with the lowest result on `0.00000000000000000001` (45.1 to 42.3 ns per document, separately measured medians). A longer 41-pair check gave short string dump 1.254×, 7-digit dump 1.001×, 9-digit dump 1.001×, Chinese DOM parse 1.003×, nested-tail owning view 0.987×, scalar_float parse(owning_view_reuse) 1.064×, archived JSON owning view 0.993×.

The secondary matrices used ten workloads and 68 cells apiece with five process pairs. Their geometric means were 1.570× on x86_64 under Rosetta and 1.428× on ARM64 with optional chfloat revision `80bd502`. Native x86 hardware, Windows and Linux were outside this measurement set.

### Batches, errors and large numeric arrays

For the small-object batch workload, 2, 8, 16 and 32 documents per call reached 14.0–39.1× across nine alternating process pairs. The caller can finish up to 1 KiB of input directly, with a cap of 128 documents. Reading the error position after 100,000 bytes of whitespace reached 1.8–2.1× across five newline spacings.

On 1,200,000 floating-point elements, median DOM throughput rose from 528 to 665 MiB/s. On 2,400,000 elements the baseline lost 15 values at the worker boundaries on this host. The revised splitter shares one comma boundary between neighboring ranges, verifies each element count and waits for all workers before fallback. It returned all 2,400,000 at a median of 5211 MiB/s. The benchmark rejects an incorrect count before timing. The Apple strtod path also uses the platform C locale directly to avoid contention between workers.

### Resource use and correctness

All 32 workloads reported matching arena usage, committed storage, input capacity and parallel storage on both revisions. The native benchmark executable measured 280,056 bytes for the baseline and 278,192 bytes for the candidate. Nine pairs of new processes per input measured peak RSS on five workloads. The difference between process medians ranged from -16 KiB on `mixed_records` to +656 KiB on `mt_objects_8m`. The report includes every RSS sample.

The seven CTest targets passed in native ARM64 Release, ARM64 ASan + UBSan, x86_64 Release under Rosetta and ARM64 with optional chfloat. Across five parsing APIs, two 60,000-input differential corpora matched the baseline on error code, offset, line, column and serialized output digests. A further 600,000 decimal inputs per build matched the configured conversion backend bit for bit across four rounding modes on native ARM64, x86_64 under Rosetta and ARM64 with chfloat. Tests also cover negative zero and malformed numeric arrays at partition boundaries.

### Stopping point and reproduction

We retained the 512-byte numeric output buffer. Both 256 and 1,024 bytes improved selected rows and lost throughput on others. Wider UTF-8 groups slowed short ordinary text, and replacing the integer-array scan with `std::from_chars` slowed long-integer arrays. Forcing inlining throughout short-root dispatch also hurt multiple scalar cases. A 64-byte quoted-string buffer slowed some string workloads compared with the preceding candidate. Two bounded word copies for 17–32 bytes improved output for wide objects with a nested tail, so we retained that version. Separately outlining the returned short-string formatter gave smaller gains on short strings and reduced numeric-root dump throughput, so we kept the direct return. The preceding version measured 1.1713× on the same matrix and the final version measured 1.1719× in a separate run. These full-matrix differences are small relative to the variation between processes. The observed trade-offs and the remaining slower cells limit the conclusion to the tested workloads and platforms.

```sh
mkdir -p build/followup-base/chjson
git show 237bfcd:include/chjson/chjson.hpp > build/followup-base/chjson/chjson.hpp
cmake -S . -B build/followup -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/followup-base"
cmake --build build/followup --config Release --parallel
ctest --test-dir build/followup -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/followup/chjson_baseline_bench \
  --candidate build/followup/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/followup/throughput.json
build/followup/chjson_bench 16 5000 3 batch 2
build/followup/chjson_bench 100000 600 3 late_error 80
build/followup/chjson_bench 2400000 5 3 large_floats
```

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
