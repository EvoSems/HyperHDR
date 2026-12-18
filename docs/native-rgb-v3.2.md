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


## V3.2.1: calibration and capture restart maintenance

- Skip an irrelevant temporary LUT for network RGB input when network HDR is
  disabled. Otherwise validate the one-plane payload and install it with decoder
  padding, including when no network LUT was allocated yet.
- Track worker frame ownership by frame sequence as well as worker index, drain
  in-flight workers before LUT writes, and reclaim outstanding buffers on
  in-place HDR changes. Full stream shutdown invalidates the old ownership
  before STREAMOFF; delayed callbacks cannot requeue an old buffer into the
  restarted stream or clear a new assignment.
- Report real VIDIOC_QBUF failures with their errno rather than report a
  stopped worker as an ioctl failure. The calibration model and LUT file
  format are unchanged.

Run the standalone regression:
```sh
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude tests/codec_test/capture_restart_lut_test.cpp -o /tmp/capture-restart-lut-selftest
/tmp/capture-restart-lut-selftest
```

For an existing configured build, stop the test process and run
`git pull --ff-only`, followed by `cmake --build build --parallel 2`
from the source directory. Reuse the existing test configuration with
`HYPERHDR_TEST_DATA=/path/to/existing/test/config bash tools/hyperhdr-v22-native-rgb-test.sh --run`.
No LUT regeneration is needed solely for this maintenance change. To validate
the restart paths, test repeated HDR on/off toggles and a fresh calibration,
then check for real driver errors and confirm the native LUT reloads.

## V3.2.2: experimental automatic tone mapping for native RGB

- Native V4L2 BGR24 and RGB24-V4L2 now support the existing automatic tone
  mapping thresholds in quarter-frame mode.
- The capture thread samples the original packed RGB bytes, computes approximate
  BT.709 brightness/chroma code values for detection only, and feeds the existing
  threshold timers. Neither the decoded image nor the LUT is modified. Padding
  bytes and truncated frames are ignored; near-black/no-picture frames reset
  the timers. This does not require RGB-to-YUV conversion of the displayed image.
- Full-resolution calibration remains manual. Disable automatic tone mapping
  when calibrating, or if automatic decisions are unsuitable for your source.

This is a **content heuristic**, not HDMI metadata detection. Dark SDR and bright
or highly saturated HDR can be misclassified. The result depends on the capture
device's code range and content; use manual HDR mode if exact switching matters.

Start with Y/U/V thresholds 180/175/160, enable delay 30 seconds and disable
delay 500 ms. Play a known SDR clip with bright neutral and saturated colors, then
a known HDR10 clip, and watch the AUTOTONEMAPPING messages and HDR state. Adjust
thresholds only on evidence from both formats. No LUT regeneration is needed.

Standalone scanner regression:
```sh
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude tests/codec_test/native_rgb_tone_mapping_test.cpp -o /tmp/native-rgb-tone-mapping-selftest
/tmp/native-rgb-tone-mapping-selftest
```

## V3.2.3: native RGB live diagnostics

When automatic tone mapping is enabled, the native RGB detector logs a
summary approximately every two seconds, using the same raw samples it already
uses for automatic decisions. To monitor manually with **no automatic switching**,
launch the test process with `HYPERHDR_NATIVE_RGB_DIAGNOSTICS=1` and disable
automatic tone mapping in the UI. Keep quarter-frame mode enabled. This option
does not apply a LUT, change thresholds, or modify decoded colors.

Each diagnostic line shows:
- actual HDR state at the start of sampling and detector state (or monitor-only);
- last valid frame's Y/U/V maxima, peak maxima across the window, and configured limits;
- counts of valid frames under/over the limits, blank, short or paused frames;
- the number of frames exceeding each individual channel threshold;
- elapsed ON/OFF timers and interruptions of pending transitions.

Last/peak are zero in a window without a valid non-black sample. A brief
difference between the detector and actual HDR state can occur as a switching
request is being delivered. The timers and reset counters are informational;
they do not change automatic behavior. While monitoring manually, compare a
known SDR source and a known HDR source using the same capture parameters.
No LUT recalibration is needed.
