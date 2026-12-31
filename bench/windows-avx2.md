# AVX2 speech synthesis on Core i5-10505

2026-12-24, source archive 0.2.1 (no Git metadata), Intel Core i5-10505, 6 cores / 12 logical processors, 256 KiB L2 per core, AVX2/FMA/F16C without AVX-512 or AVX-VNNI. PDD4 Q8_0 (SHA-256 33b87bec3b9bcc7d777b7ecdaebd2b987584883098e119949f9aaf40cb3ad25d), int8, original 48 kHz decoder, the same local voice and three requests with seeds 0, 1, 2. Total speech 17.36 s. The three texts in order:

- こんにちは。今日はいい天気ですね。
- 明日の午後は、駅前の図書館で友達と待ち合わせをしています。
- 川沿いの道をゆっくり歩いていると、遠くから電車の音が聞こえてきました。

Each pair uses the same compiler and single-row specialization. Only the number of spectral blocks grouped for AVX2 int8 on CPUs reporting L2 at most 256 KiB changed: 32/32/16 to 8/4/4 at 96/192/384 channels. Three alternating rounds, 12 threads, sequential worker requests, elapsed time excluding loading, medians (ranges). Windows used .NET Stopwatch and WSL used Python perf_counter; compare within each OS. Steal time unavailable.

| Build | Grouping | Seconds | RTFx | Codec seconds | Median peak memory |
|---|---|---:|---:|---:|---:|
| Windows GCC 15.1 | original | 3.624 (3.527–3.750) | 4.791 | 2.207 | 1975865344 bytes working set |
| Windows GCC 15.1 | smaller | 3.110 (2.967–3.131) | 5.582 | 1.654 | 1958789120 bytes working set |
| WSL2 GCC 16.1 static | original | 3.936 (3.906–4.069) | 4.410 | 2.145 | 984612 KiB RSS |
| WSL2 GCC 16.1 static | smaller | 3.506 (3.488–3.692) | 4.952 | 1.689 | 967388 KiB RSS |

Windows boot: 2026-12-14 16:10:17 JST. Matched WSL boot: 2026-12-24 10:29:55 JST. Windows median load 0.500 to 0.481 s with warm file cache. Smaller groups gave 5.219 and 5.412 RTFx on 6 and 8 Windows threads. PCM SHA-256 matched for every sentence in each matched pair. The separately installed WSL 0.2.1 release (4.263 RTFx at 12 threads, WSL boot 10:16:41 JST) and the Windows and rebuilt Linux binaries do not produce identical PCM across builds. No official reference dumps or CER test were available. The static Linux binary was a worker test only: the ISA audit flags glibc's own dispatch variants in static links; a dynamically linked glibc build of the same project objects passed the audit. The installed WSL binary was not replaced.

After the cache change, two screening rounds each of 3/5-row int8 tiles, finer/coarser job scheduling, short spin waiting, Skylake tuning with loop unrolling, forced FFT inlining, smaller bin padding, two alternative spectral groupings and 8/16/32 upsampling groups showed no consistent further speedup. None was kept. On a six-request Windows batch (the same sequence twice, queued together, 12 threads, three rounds), parallel 1/2/3/4 gave median 5.882/6.033/5.539/5.541 RTFx, and 0.585/0.951/1.416/1.847 s to first audio. The 1 vs 2 ranges overlap; keep the default of 1 for latency. All 72 batch outputs matched the sequential PCM hashes.

## Windows x64 AVX2 single-row products

2026-12-24, Intel Core Ultra 5 225H, Windows x64, boot 2026-12-13 10:34:21 JST, MinGW-w64 GCC 15.1.0 Release. Source archive 0.2.1 without Git metadata. Baseline: Windows port before specializing `tap_int8` for a single row. Both executables used `IRODORI_KERNELS=avx2` (AVX2, FMA, F16C; AVX-VNNI available but not selected, AVX-512 unavailable). Run `int8-products-bench.exe 1` and `int8-products-bench.exe 4` on each build, alternating baseline and change five times per thread count. Times include input quantization and dispatch, not weight packing.

| Rows × in × out, taps | Threads | Baseline median ms (range) | Single-row specialization median ms (range) |
|---|---:|---:|---:|
| 1 × 1280 × 3840, 1 | 1 | 0.6148 (0.5753–0.6414) | 0.2308 (0.2130–0.2322) |
| 1 × 1280 × 3840, 1 | 4 | 0.1896 (0.1888–0.2485) | 0.0830 (0.0710–0.0961) |
| 128 × 1280 × 1280, 1 | 1 | 6.4317 (6.0874–7.0383) | 6.5163 (5.7999–7.2361) |
| 128 × 1280 × 1280, 1 | 4 | 1.9159 (1.6443–2.2853) | 1.7283 (1.6567–2.4439) |
| 512 × 192 × 192, 7 | 1 | 4.1341 (3.7286–4.2289) | 3.9381 (3.8118–4.4687) |
| 512 × 192 × 192, 7 | 4 | 1.1437 (1.0588–2.0741) | 1.1128 (1.0196–1.2344) |

The single-row case avoids three padded rows. The multi-row controls overlap in range. All checksums matched; kernels-check compared the single-row int8 output to plain exactly for F32, F16 and Q8_0 weights. Maximum sampled process peak working set across runs: 30,539,776 bytes baseline, 32,317,440 bytes changed. Steal time unavailable. No model or official dumps were present, so these are synthetic kernel timings, not speech throughput or an audio comparison.
