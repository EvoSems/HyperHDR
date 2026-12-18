# Experimental native RGB24/BGR24 capture and HDR10 calibration (v22)

This branch extends the v1 experimental patch tested on HyperHDR v22.0.0.0 (upstream commit `e5bda285227cbd38bce60da6a442dde936fd9e7a`). The original code-only commit is `2793470b5bdbbe6a942d32d114cc286a8ca5c8db`; the original branch `experimental/v22-native-rgb24` remains available as a rollback. It is not an official HyperHDR release.

## What changed

- Linux V4L2 packed BGR3 and RGB3 formats (shown as `bgr24` and `rgb24-v4l2` respectively); top-down decoding, correct channel order and row stride. The legacy bottom-up RGB24 decoder remains separate.
- HDR10/PQ calibration from the existing test-board capture. Fit an affine correction in PQ/BT.2020 code space with held-out samples and validation; save diagnostics on failure without overwriting the previous LUT.
- Separate native HDR LUT (`lut_native_bgr24.3d` or `lut_native_rgb24.3d`, 50,331,648 bytes), used when its corresponding format and HDR tone mapping are selected. The combined YUV LUT and existing calibrator are not replaced.
- Standalone decoder and native calibration tests.

The model assumes the reference patterns represent sRGB mapped to BT.2020/PQ with 200-nit white. It is a deliberately experimental correction, not a general 10-bit HDR renderer or display colorimeter calibration. SDR uses the direct path with HDR tone mapping off; separate SDR correction, LCH correction in the native branch, HLG/Dolby Vision and new auto-HDR switching are not implemented.

## V2: validated local residual refinement

After the existing PQ/SDR validation passes, the calibrator learns residuals between the affine model's rendered sRGB and the measured reference sRGB on the existing 80% training partition. It estimates corrections with the 64 nearest samples in rendered RGB space, uses Gaussian weighting, limits correction to 16 output code values, and fades away from support in capture-code space, near black/white and near-neutral chroma. It requires a meaningful improvement on held-out **quantized LUT outputs**, no worsening of maximum channel error, and no material regression in dark or near-neutral groups. Otherwise it creates the original validated affine LUT. Invalid HDR captures still fail without overwriting the existing LUT. Neither method requires extra work during live capture: the native 48 MiB LUT format is unchanged.

Offline C++ replay of the private 4,913-colour MS2130S HDR calibration samples produced these results on the original 983 held-out patches:

| Metric | V1 affine | V2 refinement |
| --- | ---: | ---: |
| Byte-output sRGB RMSE | 4.590/255 (1.80%) | 4.160/255 (1.63%) |
| Maximum channel error | 52/255 | 38/255 |
| Table size | 50,331,648 B | 50,331,648 B |

The integrated C++ algorithm matches the offline prototype to within one code value: 321 of 16,777,216 entries differ (nearest-neighbour tie/numeric ordering). It modified 268,864 entries relative to the original LUT, with no change exceeding 16 codes. The original holdout was used to choose the algorithm, so this is exploratory validation, not an independent test or a guarantee of improvement on every device. No sample file or device-specific LUT is committed. The v2 full GUI build and live calibration still need ARM64 Pi testing; the standalone C++ tests and complete LUT replay passed in the development environment. The existing runtime HDR path and YUV calibration are unchanged.

## V1 bench test (reported 2026-12-18)

- Raspberry Pi 4 Model B, 2 GB, Raspberry Pi OS 64-bit, kernel 6.18.65+rpt-rpi-v8.
- MS2130S (V3, VID:PID 345f:2132), libre213x v0.6.5 with a custom HDR10-capable EDID; USB SuperSpeed.
- macOS HDMI source; receiver telemetry confirmed 1920x1080p60, HDR10 PQ, BT.2020, YCbCr 4:2:2 limited range, reported 8 bpc before moving the grabber to the Pi. UVC output BGR3 is 8-bit per channel.
- With the original SDR-only EDID, the HDR-specific calibrator correctly rejected the samples. After enabling HDR output with the modified EDID, the calibration completed and the native LUT was created and loaded.

| Measurement | Result |
| --- | --- |
| Capture configuration | 1920x1080 BGR3 at 60 fps, 5760 B/line |
| Actual USB capture | 58.95 and 57.22 fps in two logged intervals |
| Captured frames / invalid | 3537 + 3433 / 0 |
| Held-out PQ code-value RMSE | 0.707 / 255 (max 2.160) |
| SDR hypothesis RMSE | 20.854 / 255 |
| Held-out sRGB code-value RMSE | 4.583 / 255 (uncorrected 17.453) |
| Relative reduction in sRGB RMSE | 73.7% |
| Measured reference black / 200-nit white | (16,16,16) / (142,142,142) |
| Generated LUT | 50,331,648 bytes |
| Temperature / throttle | 41.8 C / 0x0 |

The metrics are **digital code-value errors on held-out calibration patches**, not Delta E, perceptual percentage accuracy, independent reference measurements, or proof that RGB is superior to YUV. Physical LEDs were disconnected during this bench test; LED output performance has not been validated. RGB3 (as opposed to BGR3), other grabbers, long-duration testing, source/range changes, and independent color comparison remain to be tested. The YUV LUT remained present and unchanged.

## Reproduce the tested build on ARM64 Raspberry Pi OS

The [build/test script](../tools/hyperhdr-v22-native-rgb-test.sh) now builds the actual checked-out v2 source rather than applying the old embedded v1 patch. It installs build dependencies without removal, uses a copied configuration in test mode, and does not replace the installed HyperHDR binary/service. For a fresh build, clone the v2 branch directly:

```sh
git clone --recurse-submodules --branch experimental/v22-native-rgb24-v2 https://github.com/EvoSems/HyperHDR.git
cd HyperHDR
bash tools/hyperhdr-v22-native-rgb-test.sh --probe
bash tools/hyperhdr-v22-native-rgb-test.sh --build
bash tools/hyperhdr-v22-native-rgb-test.sh --run
```

For a previously created test configuration, set `HYPERHDR_TEST_DATA` to its existing test directory before using `--run`. Ctrl+C stops the experimental process and restores the original service if it was previously running. The script is targeted at Raspberry Pi OS ARM64 with the system HyperHDR service already installed.

For development directly on this fork, use the upstream build instructions for v22, with the submodules initialized. The standalone tests can be run from the root of this branch:

```sh
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude tests/codec_test/bgr24_topdown_test.cpp -o /tmp/bgr24-topdown-selftest
/tmp/bgr24-topdown-selftest
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude tests/codec_test/native_rgb_calibration_test.cpp -o /tmp/native-rgb-calibration-selftest
/tmp/native-rgb-calibration-selftest
```

For HDR calibration select native BGR24/RGB24, full frame without cropping/quarter scaling, turn off automatic HDR switching, disable LCH correction and use the official [HyperHDR HDR test pattern](https://wiki.hyperhdr.eu/LUT-calibration). Confirm genuine HDR10 PQ input on the HDMI receiver. After calibration enable HDR tone mapping and check the log for `Native RGB refinement accepted` (or the explicit affine fallback), `Native RGB LUT saved` and `Loaded native RGB HDR LUT`. A normal fresh calibration automatically invokes v2; it does not require downloading a precomputed LUT. Rebuilding alone does not rewrite an existing LUT. The optional standalone CSV replay can also test private measurements without a GUI: `/tmp/native-rgb-calibration-selftest /path/to/lut_native_bgr24_samples.csv /tmp/test-lut.3d`. Do not publish device-specific samples or LUTs. For SDR use tone mapping off. Keep the generated LUT and samples local; calibration depends on the particular capture device and source configuration.

## Next steps

- Independent color-reference test comparing BGR24 and NV12/YUYV with equivalent capture settings.
- Test physical LEDs, real video sources, source/range switches, RGB3 capture, regression behavior for YUV modes, and long-duration streaming.
- Review native color conversion and memory/CPU footprint with upstream maintainers; port/clean up against current upstream before any production integration.

