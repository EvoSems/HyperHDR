# Experimental native RGB24 calibration V3.2

V3.2 is a calibration-time refinement layered over the existing validated V2/V3.1 model. It preserves the previous model if the new refinement fails validation. The native 48 MiB LUT format is unchanged.

## Changes

- Neutral-axis correction within measured support, with a smooth fade near the axis.
- Compact residual correction for mixed saturated colours and separate primary-axis protection.
- Fixed-grid strength selection on inner training folds, followed by an outer validation gate.
- Guardrails for overall and worst-case channel error, perceptual error, shadows, near-neutral colours, warm midtones, primaries and boundary leakage.
- Standalone validation and complete LUT indexing tests.

This is experimental software. Validate with a fresh measurement session before promotion. The native LUT does not replace the existing YUV LUT.

## Build and test

```sh
git clone --recurse-submodules --branch experimental/v22-native-rgb24-v3.2 https://github.com/EvoSems/HyperHDR.git
cd HyperHDR
bash tools/hyperhdr-v22-native-rgb-test.sh --probe
bash tools/hyperhdr-v22-native-rgb-test.sh --build
bash tools/hyperhdr-v22-native-rgb-test.sh --run
```

For standalone developer validation from the repository root:

```sh
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude tests/codec_test/native_rgb_calibration_test.cpp -o /tmp/native-rgb-calibration-selftest
/tmp/native-rgb-calibration-selftest
```

The preceding V3.1 branch is retained for rollback. No device-specific calibration files or generated LUTs are part of this change.
