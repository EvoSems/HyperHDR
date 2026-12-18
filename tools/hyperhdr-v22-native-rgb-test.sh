#!/usr/bin/env bash
# Experimental HyperHDR v22.0.0.0 native RGB3/BGR3 capture and HDR10 LUT calibration.
# Builds in a new source directory; does not install or replace system HyperHDR.
# Usage: bash hyperhdr-v22-native-rgb-test.sh [--build|--probe|--run]
set -euo pipefail

TAG=v22.0.0.0
SRC="${HYPERHDR_RGB_SRC:-$HOME/HyperHDR-v22.0.0.0-native-rgb-test}"
SERVICE="${HYPERHDR_SERVICE:-hyperhdr@$(id -un)}"
JOBS="${JOBS:-1}"
MODE="${1:---build}"

if [[ "$(id -u)" = 0 ]]; then
    echo "Run as your normal Pi user, not as root."
    exit 1
fi

stop_service_for_test() {
    if [[ "$(systemctl show "$SERVICE" --property=LoadState --value)" != loaded ]]; then
        echo "Service $SERVICE was not found. Set HYPERHDR_SERVICE to the installed unit."
        exit 1
    fi
    local was_active=0
    if systemctl is-active --quiet "$SERVICE"; then was_active=1; fi
    sudo -v
    if [[ "$was_active" == 1 ]]; then
        trap 'echo "Restoring original HyperHDR service..."; sudo systemctl start "$SERVICE"' EXIT
    fi
    trap 'exit 130' INT
    trap 'exit 143' TERM
    sudo systemctl stop "$SERVICE"
}

case "$MODE" in
    --probe)
        command -v v4l2-ctl >/dev/null || { echo "Install v4l-utils first."; exit 1; }
        DEV="${VIDEO_DEVICE:-/dev/video0}"
        echo "Supported formats on $DEV:"
        FORMATS="$(v4l2-ctl -d "$DEV" --list-formats-ext)"
        printf '%s\n' "$FORMATS"
        FOURCC="${VIDEO_FOURCC:-BGR3}"
        [[ "$FOURCC" == BGR3 || "$FOURCC" == RGB3 ]] || { echo "Select BGR3 or RGB3"; exit 1; }
        if ! grep -Fq "'$FOURCC'" <<< "$FORMATS"; then
            echo "$FOURCC is not enumerated on $DEV. Check the correct capture node."
            exit 1
        fi
        stop_service_for_test
        WIDTH="${WIDTH:-1280}"; HEIGHT="${HEIGHT:-720}"; FPS="${FPS:-60}"
        echo "Testing native $FOURCC at ${WIDTH}x${HEIGHT}@${FPS} (120 frames; 15s timeout)..."
        timeout 15s v4l2-ctl -d "$DEV" \
            --set-fmt-video=width="$WIDTH",height="$HEIGHT",pixelformat="$FOURCC" \
            --set-parm="$FPS" --get-fmt-video --get-parm \
            --stream-mmap=4 --stream-count=120 --stream-to=/dev/null
        echo "Capture request completed. Confirm the reported format was $FOURCC."
        exit 0
        ;;
    --run)
        BIN="$SRC/build/bin/hyperhdr"
        if [[ ! -x "$BIN" ]]; then
            echo "Build the experimental executable first: $0 --build"
            exit 1
        fi
        if [[ -n "${HYPERHDR_TEST_DATA:-}" ]]; then
            RUN_DATA="$(realpath -e "$HYPERHDR_TEST_DATA")"
            case "$RUN_DATA" in
                "$HOME"/hyperhdr-native-rgb-config.*) ;;
                *) echo "Only an existing native RGB test config directory may be resumed."; exit 1 ;;
            esac
            [[ -f "$RUN_DATA/db/hyperhdr.db" ]] || { echo "Test database missing"; exit 1; }
            stop_service_for_test
            echo "Resuming separate test configuration $RUN_DATA"
        else
            DATA="${HYPERHDR_USERDATA:-}"
            if [[ -z "$DATA" ]]; then
                candidates=()
                for d in "$HOME/.hyperhdr" "$HOME/.config/HyperHDR" "$HOME/.config/hyperhdr"; do
                    if [[ -f "$d/db/hyperhdr.db" ]]; then candidates+=("$d"); fi
                done
                if [[ "${#candidates[@]}" != 1 ]]; then
                    echo "Cannot uniquely locate the existing HyperHDR database."
                    echo "Check: systemctl cat $SERVICE"
                    echo "Then run with HYPERHDR_USERDATA=/path/to/data $0 --run"
                    exit 1
                fi
                DATA="${candidates[0]}"
            fi
            if [[ ! -f "$DATA/db/hyperhdr.db" ]]; then
                echo "Existing HyperHDR database not found: $DATA/db/hyperhdr.db"
                exit 1
            fi
            RUN_DATA="$(mktemp -d "$HOME/hyperhdr-native-rgb-config.XXXXXX")"
            stop_service_for_test
            echo "Copying configuration from $DATA to separate test directory $RUN_DATA"
            cp -a "$DATA/." "$RUN_DATA/"
        fi
        echo "Starting experimental HyperHDR; select BGR24 (BGR3) or rgb24-v4l2 (RGB3) in the video grabber."
        echo "Use SDR first with tone mapping off. For HDR calibration, use the official HDR10 test video. Ctrl+C restores the original service."
        cd "$SRC/build"
        echo "Test diagnostics and generated LUT files remain in $RUN_DATA"
        "$BIN" --service --userdata "$RUN_DATA" --debug 2>&1 | tee "$RUN_DATA/native-rgb-test.log"
        exit 0
        ;;
    --build)
        ;;
    *)
        echo "Usage: $0 [--build|--probe|--run]"
        exit 2
        ;;
esac

if [[ "$(uname -m)" != aarch64 ]]; then
    echo "This build script targets a 64-bit Raspberry Pi OS installation (aarch64)."
    exit 1
fi
if [[ ! "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "Invalid JOBS; use a positive integer."
    exit 1
fi

echo "Installing upstream build dependencies (no package removals)."
sudo apt-get update
sudo apt-get install -y --no-remove \
    build-essential cmake flatbuffers-compiler git libasound2-dev \
    libayatana-appindicator3-dev libegl-dev libflatbuffers-dev libftdi1-dev \
    libgl-dev libglvnd-dev libgtk-3-dev liblzma-dev libpipewire-0.3-dev \
    libssl-dev libsystemd-dev libturbojpeg0-dev libusb-1.0-0-dev libx11-dev \
    libzstd-dev ninja-build patchelf pkg-config python3 qt6-serialport-dev \
    qt6-base-dev unzip wget chrpath libudev-dev v4l-utils

if [[ ! -e "$SRC" ]]; then
    git clone --recursive --depth 1 --branch "$TAG" \
        https://github.com/awawa-dev/HyperHDR.git "$SRC"
fi
cd "$SRC"
if [[ "$(git rev-parse HEAD)" != "$(git rev-parse "$TAG^{commit}")" ]]; then
    echo "Source checkout is not the expected release: $TAG."
    exit 1
fi
git submodule update --init --recursive

PATCH="$(mktemp)"
trap 'rm -f "$PATCH"' EXIT
cat > "$PATCH" <<'HYPERHDR_NATIVE_RGB_PATCH'
diff --git a/include/lut-calibrator/LutCalibrator.h b/include/lut-calibrator/LutCalibrator.h
index f8644bc..1489f95 100644
--- a/include/lut-calibrator/LutCalibrator.h
+++ b/include/lut-calibrator/LutCalibrator.h
@@ -96,6 +96,8 @@ private:
 	void error(QString message);
 	void handleImage(const Image<ColorRgb>& image);
 	void calibration();
+	void calibrateNativeRgb();
+	int _nativeRgbMode = -1; // -1 unknown, 0 existing YUV, 1 BGR3, 2 RGB3
 	bool setTestData();
 	void capturedPrimariesCorrection(ColorSpaceMath::HDR_GAMMA gamma, double gammaHLG, double nits, int coef, linalg::mat<double, 3, 3>& convert_bt2020_to_XYZ, linalg::mat<double, 3, 3>& convert_XYZ_to_corrected, bool printDebug = false);	
 
diff --git a/include/lut-calibrator/NativeRgbCalibration.h b/include/lut-calibrator/NativeRgbCalibration.h
new file mode 100644
index 0000000..15722b9
--- /dev/null
+++ b/include/lut-calibrator/NativeRgbCalibration.h
@@ -0,0 +1,143 @@
+// SPDX-License-Identifier: MIT
+#pragma once
+// Experimental native 8-bit RGB HDR10 calibration for HyperHDR's 17^3
+// reference board. No Qt or YUV conversion dependency.
+#include <algorithm>
+#include <array>
+#include <cmath>
+#include <cstdint>
+#include <vector>
+#include <limits>
+#include <cstddef>
+
+namespace NativeRgbCalibration {
+using RGB = std::array<double,3>;
+using ByteRGB = std::array<uint8_t,3>;
+constexpr double ReferenceWhiteNits = 200.0;
+constexpr std::size_t PlaneBytes = 256u*256u*3u;
+constexpr std::size_t LutBytes = 256u*PlaneBytes;
+struct Sample { RGB captured; RGB reference; }; // normalized RGB bytes, reference sRGB
+struct Model {
+    std::array<std::array<double,4>,3> affine{};
+    double pqRmse = 0, pqMax = 0, sdrRmse = 0;
+    double rgbRmse = 0, rgbMax = 0, baselineRgbRmse = 0;
+};
+inline double clip(double x) { return std::clamp(x,0.0,1.0); }
+inline double srgbDecode(double x) { x=clip(x); return x<=0.04045 ? x/12.92 : std::pow((x+0.055)/1.055,2.4); }
+inline double srgbEncode(double x) { x=clip(x); return x<=0.0031308 ? 12.92*x : 1.055*std::pow(x,1.0/2.4)-0.055; }
+inline double pqEncode(double nits) {
+    constexpr double m1=2610.0/16384,m2=2523.0/32,c1=3424.0/4096,c2=2413.0/128,c3=2392.0/128;
+    double t=std::pow(clip(nits/10000.0),m1);
+    return std::pow((c1+c2*t)/(1+c3*t),m2);
+}
+inline double pqDecode(double x) {
+    constexpr double m1=2610.0/16384,m2=2523.0/32,c1=3424.0/4096,c2=2413.0/128,c3=2392.0/128;
+    double t=std::pow(clip(x),1/m2);
+    return 10000.0*std::pow(std::max(t-c1,0.0)/(c2-c3*t),1/m1);
+}
+// BT.709/sRGB and BT.2020 linear RGB, both D65.
+inline RGB to2020(const RGB& v) {
+    return {0.627404*v[0]+0.329283*v[1]+0.043313*v[2],
+            0.069097*v[0]+0.919540*v[1]+0.011363*v[2],
+            0.016391*v[0]+0.088013*v[1]+0.895596*v[2]};
+}
+inline RGB to709(const RGB& v) {
+    return {1.660491*v[0]-0.587641*v[1]-0.072850*v[2],
+            -0.124550*v[0]+1.132900*v[1]-0.008350*v[2],
+            -0.018151*v[0]-0.100579*v[1]+1.118730*v[2]};
+}
+inline RGB expectedPq(const RGB& reference) {
+    auto v=to2020({srgbDecode(reference[0]),srgbDecode(reference[1]),srgbDecode(reference[2])});
+    for(auto& c:v) c=pqEncode(c*ReferenceWhiteNits);
+    return v;
+}
+inline RGB transform(const Model& m, const RGB& x) {
+    RGB out{};
+    for (int c=0;c<3;++c) out[c]=m.affine[c][0]*x[0]+m.affine[c][1]*x[1]+m.affine[c][2]*x[2]+m.affine[c][3];
+    return out;
+}
+inline RGB mapPq(RGB p) {
+    for(auto& x:p) x=pqDecode(x)/ReferenceWhiteNits;
+    auto out=to709(p);
+    // Simple ambient-light rendering: keep reference white at full output,
+    // preserve positive channel ratios above white; no claim of display-grade HDR roll-off.
+    double peak=std::max({1.0,out[0],out[1],out[2]});
+    for(auto& x:out) x=srgbEncode(x/peak);
+    return out;
+}
+inline ByteRGB mapByte(const Model& m, uint8_t r,uint8_t g,uint8_t b) {
+    auto rgb=mapPq(transform(m,{r/255.0,g/255.0,b/255.0}));
+    return {uint8_t(std::lround(rgb[0]*255)),uint8_t(std::lround(rgb[1]*255)),uint8_t(std::lround(rgb[2]*255))};
+}
+// Fit an affine correction in code space from *measured* RGB to known
+// PQ/BT.2020 values. Reserve every fifth sample for out-of-fit validation.
+inline bool fitAffine(const std::vector<Sample>& samples,bool pq,Model& model) {
+    double a[4][7]{};
+    for(std::size_t i=0;i<samples.size();++i) {
+        if(i%5==0) continue;
+        const auto& s=samples[i]; auto t=pq?expectedPq(s.reference):s.reference;
+        double x[4]={s.captured[0],s.captured[1],s.captured[2],1.0};
+        for(int row=0;row<4;++row) {
+            for(int col=0;col<4;++col) a[row][col]+=x[row]*x[col];
+            for(int c=0;c<3;++c) a[row][4+c]+=x[row]*t[c];
+        }
+    }
+    for(int col=0;col<4;++col) {
+        int pivot=col;
+        for(int row=col+1;row<4;++row) if(std::abs(a[row][col])>std::abs(a[pivot][col])) pivot=row;
+        if(!std::isfinite(a[pivot][col]) || std::abs(a[pivot][col])<1e-9) return false;
+        for(int j=0;j<7;++j) std::swap(a[pivot][j],a[col][j]);
+        const double div=a[col][col];
+        for(int j=col;j<7;++j) a[col][j]/=div;
+        for(int row=0;row<4;++row) if(row!=col) {
+            const double f=a[row][col];
+            for(int j=col;j<7;++j) a[row][j]-=f*a[col][j];
+        }
+    }
+    for(int c=0;c<3;++c) for(int j=0;j<4;++j) {
+        model.affine[c][j]=a[j][4+c];
+        if(!std::isfinite(model.affine[c][j])) return false;
+    }
+    return true;
+}
+inline bool fit(const std::vector<Sample>& samples,Model& model) {
+    if(samples.size()!=17u*17u*17u) return false;
+    for(const auto& s:samples) for(double c:s.captured) if(!std::isfinite(c)||c<0||c>1) return false;
+    for(const auto& s:samples) for(double c:s.reference) if(!std::isfinite(c)||c<0||c>1) return false;
+    Model sdr;
+    if(!fitAffine(samples,true,model)||!fitAffine(samples,false,sdr)) return false;
+    double pqSq=0,sdrSq=0,rgbSq=0,baselineSq=0,maxPq=0,maxRgb=0; std::size_t n=0;
+    for(std::size_t i=0;i<samples.size();i+=5) {
+        const auto& s=samples[i]; auto expected=expectedPq(s.reference);
+        auto p=transform(model,s.captured), d=transform(sdr,s.captured);
+        auto mapped=mapPq(p), baseline=mapPq(s.captured);
+        for(int c=0;c<3;++c) {
+            double e=(p[c]-expected[c])*255, se=(d[c]-s.reference[c])*255;
+            double re=(mapped[c]-s.reference[c])*255, be=(baseline[c]-s.reference[c])*255;
+            pqSq+=e*e; sdrSq+=se*se; rgbSq+=re*re; baselineSq+=be*be;
+            maxPq=std::max(maxPq,std::abs(e)); maxRgb=std::max(maxRgb,std::abs(re)); ++n;
+        }
+    }
+    model.pqRmse=std::sqrt(pqSq/n); model.sdrRmse=std::sqrt(sdrSq/n);
+    model.rgbRmse=std::sqrt(rgbSq/n); model.baselineRgbRmse=std::sqrt(baselineSq/n);
+    model.pqMax=maxPq; model.rgbMax=maxRgb;
+    // Refuse unknown transfer functions, SDR video, clipping/strongly distorted
+    // captures, swapped channels, or implausible extrapolation. Do not replace an
+    // existing LUT on failure. This is deliberately conservative for testing.
+    for(int c=0;c<3;++c) {
+        if(model.affine[c][c]<0.65||model.affine[c][c]>1.55||std::abs(model.affine[c][3])>0.15) return false;
+        for(int j=0;j<3;++j) if(j!=c&&std::abs(model.affine[c][j])>0.30) return false;
+    }
+    return model.pqRmse<=3.0 && model.pqMax<=12.0 && model.pqRmse+0.5<model.sdrRmse
+        && model.rgbRmse<=12.0 && model.rgbMax<=65.0
+        && model.rgbRmse<=model.baselineRgbRmse+0.5;
+}
+inline void fillPlane(const Model& model,uint8_t b,uint8_t* dest) {
+    // R fastest, then G, then B, packed RGB output matches HyperHDR LUT_INDEX.
+    for(int g=0;g<256;++g) for(int r=0;r<256;++r) {
+        auto out=mapByte(model,uint8_t(r),uint8_t(g),b);
+        const std::size_t idx=(std::size_t(g)*256+r)*3;
+        std::copy(out.begin(),out.end(),dest+idx);
+    }
+}
+}
diff --git a/include/utils/Bgr24Decoder.h b/include/utils/Bgr24Decoder.h
new file mode 100644
index 0000000..968be1f
--- /dev/null
+++ b/include/utils/Bgr24Decoder.h
@@ -0,0 +1,45 @@
+// SPDX-License-Identifier: MIT
+#pragma once
+#include <cstdint>
+#include <cstddef>
+
+namespace BGR24_DECODER
+{
+    // The V4L2 BGR3 memory layout is B,G,R in successive bytes, top row first.
+    // Output is tightly packed RGB. Use the same RGB LUT index as the existing
+    // RGB24 decoder; do not read/write a fourth byte past a 3-byte pixel.
+    template<bool Quarter, bool ToneMapping, bool InputBgr = true>
+    static inline void decode(
+        const uint8_t* data, int lineLength,
+        int cropLeft, int cropTop, int outputWidth, int outputHeight,
+        const uint8_t* lut, uint8_t* dest)
+    {
+        constexpr int step = Quarter ? 2 : 1;
+        for (int y = 0; y < outputHeight; ++y)
+        {
+            const auto* src = data + static_cast<std::size_t>(cropTop + y * step) * lineLength
+                + static_cast<std::size_t>(cropLeft) * 3;
+            for (int x = 0; x < outputWidth; ++x)
+            {
+                const uint8_t r = src[InputBgr ? 2 : 0], g = src[1], b = src[InputBgr ? 0 : 2];
+                if constexpr (ToneMapping)
+                {
+                    const auto index = (static_cast<std::size_t>(r)
+                        | (static_cast<std::size_t>(g) << 8)
+                        | (static_cast<std::size_t>(b) << 16)) * 3;
+                    dest[0] = lut[index];
+                    dest[1] = lut[index + 1];
+                    dest[2] = lut[index + 2];
+                }
+                else
+                {
+                    dest[0] = r;
+                    dest[1] = g;
+                    dest[2] = b;
+                }
+                dest += 3;
+                src += 3 * step;
+            }
+        }
+    }
+}
diff --git a/include/utils/PixelFormat.h b/include/utils/PixelFormat.h
index 438ae0e..8e364a2 100644
--- a/include/utils/PixelFormat.h
+++ b/include/utils/PixelFormat.h
@@ -13,6 +13,8 @@ enum class PixelFormat {
 	NV12,
 	MJPEG,
 	P010,
+	BGR24,
+	RGB24_V4L2,
 	NO_CHANGE
 };
 
@@ -32,6 +34,14 @@ inline PixelFormat parsePixelFormat(const QString& pixelFormat)
 	{
 		return PixelFormat::RGB24;
 	}
+	else if (format.compare("rgb24-v4l2") == 0 || format.compare("rgb3") == 0)
+	{
+		return PixelFormat::RGB24_V4L2;
+	}
+	else if (format.compare("bgr24") == 0 || format.compare("bgr3") == 0)
+	{
+		return PixelFormat::BGR24;
+	}
 	else if (format.compare("xrgb") == 0)
 	{
 		return PixelFormat::XRGB;
@@ -71,6 +81,14 @@ inline QString pixelFormatToString(const PixelFormat& pixelFormat)
 	{
 		return "rgb24";
 	}
+	else if (pixelFormat == PixelFormat::RGB24_V4L2)
+	{
+		return "rgb24-v4l2";
+	}
+	else if (pixelFormat == PixelFormat::BGR24)
+	{
+		return "bgr24";
+	}
 	else if (pixelFormat == PixelFormat::XRGB)
 	{
 		return "xrgb";
diff --git a/sources/grabber/linux/v4l2/V4L2Grabber.cpp b/sources/grabber/linux/v4l2/V4L2Grabber.cpp
index 4a7d931..5578fd9 100644
--- a/sources/grabber/linux/v4l2/V4L2Grabber.cpp
+++ b/sources/grabber/linux/v4l2/V4L2Grabber.cpp
@@ -81,7 +81,8 @@ static const V4L2Grabber::HyperHdrFormat supportedFormats[] =
 	{ V4L2_PIX_FMT_YUYV,   PixelFormat::YUYV },
 	{ V4L2_PIX_FMT_UYVY,   PixelFormat::UYVY },
 	{ V4L2_PIX_FMT_XRGB32, PixelFormat::XRGB },
-	{ V4L2_PIX_FMT_RGB24,  PixelFormat::RGB24 },
+	{ V4L2_PIX_FMT_RGB24,  PixelFormat::RGB24_V4L2 },
+	{ V4L2_PIX_FMT_BGR24,  PixelFormat::BGR24 },
 	{ V4L2_PIX_FMT_YUV420, PixelFormat::I420 },
 	{ V4L2_PIX_FMT_NV12,   PixelFormat::NV12 },
 	{ V4L2_PIX_FMT_MJPEG,  PixelFormat::MJPEG },
@@ -152,7 +153,7 @@ void V4L2Grabber::setHdrToneMappingEnabled(int mode)
 				|| (_actualVideoFormat == PixelFormat::P010) || (_actualVideoFormat == PixelFormat::MJPEG))
 				loadLutFile(PixelFormat::YUYV);
 			else
-				loadLutFile(PixelFormat::RGB24);
+				loadLutFile((_actualVideoFormat == PixelFormat::BGR24 || _actualVideoFormat == PixelFormat::RGB24_V4L2) ? _actualVideoFormat : PixelFormat::RGB24);
 			_V4L2WorkerManager.Start();
 		}
 		emit SignalSetNewComponentStateToAllInstances(hyperhdr::Components::COMP_HDR, (mode != 0));
@@ -270,7 +271,7 @@ bool V4L2Grabber::init()
 			if (_enc != PixelFormat::NO_CHANGE)
 			{
 				strict = true;
-				if (val.pf != _enc)
+				if (val.pf != _enc && !(_enc == PixelFormat::RGB24 && val.pf == PixelFormat::RGB24_V4L2))
 					continue;
 			}
 
@@ -1025,11 +1026,25 @@ bool V4L2Grabber::init_device(QString selectedDeviceName, DevicePropertiesItem p
 		break;
 
 		case V4L2_PIX_FMT_RGB24:
+		case V4L2_PIX_FMT_BGR24:
 		{
-			loadLutFile(PixelFormat::RGB24);
-			_actualVideoFormat = PixelFormat::RGB24;
-			_frameByteSize = props.x * props.y * 3;
-			Info(_log, "Video pixel format is set to: RGB24");
+			if (fmt.fmt.pix.width != static_cast<unsigned int>(props.x) ||
+				fmt.fmt.pix.height != static_cast<unsigned int>(props.y))
+			{
+				throw_exception("Packed RGB driver returned an unexpected resolution");
+				return false;
+			}
+			if (_lineLength == 0)
+				_lineLength = props.x * 3;
+			if (_lineLength < props.x * 3)
+			{
+				throw_exception("Invalid packed RGB bytesperline");
+				return false;
+			}
+			_actualVideoFormat = fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_BGR24 ? PixelFormat::BGR24 : PixelFormat::RGB24_V4L2;
+			loadLutFile(_actualVideoFormat);
+			_frameByteSize = _lineLength * (props.y - 1) + props.x * 3;
+			Info(_log, "Video pixel format is set to: {:s} (native packed RGB, top-down)", pixelFormatToString(_actualVideoFormat));
 		}
 		break;
 
@@ -1071,7 +1086,7 @@ bool V4L2Grabber::init_device(QString selectedDeviceName, DevicePropertiesItem p
 
 		default:
 		{
-			throw_exception("Only pixel formats MJPEG, YUYV, RGB24, XRGB, I420 and NV12 are supported");
+			throw_exception("Only pixel formats MJPEG, YUYV, UYVY, RGB24, BGR24, XRGB, I420, NV12 and P010 are supported");
 
 			return false;
 		}
@@ -1257,7 +1272,7 @@ bool V4L2Grabber::process_image(v4l2_buffer* buf, const void* frameImageBuffer,
 							}
 							else
 							{
-								loadLutFile(PixelFormat::RGB24, true);
+								loadLutFile((_actualVideoFormat == PixelFormat::BGR24 || _actualVideoFormat == PixelFormat::RGB24_V4L2) ? _actualVideoFormat : PixelFormat::RGB24, true);
 							}
 
 							if (!_lutBufferInit)
diff --git a/sources/lut-calibrator/LutCalibrator.cpp b/sources/lut-calibrator/LutCalibrator.cpp
index 979b5ee..35d266a 100644
--- a/sources/lut-calibrator/LutCalibrator.cpp
+++ b/sources/lut-calibrator/LutCalibrator.cpp
@@ -39,6 +39,9 @@
 #endif
 
 #include <QCoreApplication>
+#include <QSaveFile>
+#include <QTextStream>
+#include <lut-calibrator/NativeRgbCalibration.h>
 #include <QRunnable>
 #include <QThreadPool>
 #include <utils/Logger.h>
@@ -344,6 +347,7 @@ void LutCalibrator::startHandler()
 	_capturedColors.reset();
 	_capturedColors = std::make_shared<CapturedColors>();
 	bestResult = std::make_shared<BestResult>();
+	_nativeRgbMode = -1;
 
 	if (setTestData())
 	{
@@ -444,15 +448,24 @@ void LutCalibrator::handleImage(const Image<ColorRgb>& image)
 	}
 
 	auto pixelFormat = image.getOriginFormat();
-	if (pixelFormat != PixelFormat::NV12 && pixelFormat != PixelFormat::MJPEG && pixelFormat != PixelFormat::YUYV && pixelFormat != PixelFormat::P010)
+	const int nativeMode = pixelFormat == PixelFormat::BGR24 ? 1 :
+		(pixelFormat == PixelFormat::RGB24_V4L2 ? 2 : 0);
+	if (!nativeMode && pixelFormat != PixelFormat::NV12 && pixelFormat != PixelFormat::MJPEG && pixelFormat != PixelFormat::YUYV && pixelFormat != PixelFormat::P010)
 	{
-		error("Only NV12/MJPEG/YUYV/P010 video format for the USB grabber and NV12 for the flatbuffers source are supported for the LUT calibration.");
+		error("Unsupported calibration format. Use NV12/MJPEG/YUYV/P010 or native Linux BGR24/RGB24-V4L2.");
 		return;
 	}
-	else if (pixelFormat == PixelFormat::P010)
+	if (_nativeRgbMode != -1 && _nativeRgbMode != nativeMode)
 	{
-		bestResult->signal.isSourceP010 = true;
+		_forcedExit = true;
+		error("Capture format changed during calibration; start again with a fixed format.");
+		return;
 	}
+	if (_nativeRgbMode == -1 && nativeMode)
+		Info(_log, "Experimental native RGB calibration: capture HDR10 PQ/BT.2020 test boards; existing YUV LUT will be preserved");
+	_nativeRgbMode = nativeMode;
+	if (pixelFormat == PixelFormat::P010)
+		bestResult->signal.isSourceP010 = true;
 
 	int boardIndex = -1;
 
@@ -1623,6 +1636,97 @@ QString LutCalibrator::CreateLutFile(const LoggerName& _log, QString _rootPath,
 	return QString();
 }
 
+// Reuse only the board geometry and raw sample histogram. Do not feed RGB
+// through the YUV aggregate (which intentionally sets neutral U/V to 128),
+// YUV fine-tuning, or YUV LUT generator.
+void LutCalibrator::calibrateNativeRgb()
+{
+	using namespace NativeRgbCalibration;
+	const QString stem = _nativeRgbMode == 1 ? "lut_native_bgr24" : "lut_native_rgb24";
+	const QString path = _rootPath + "/" + stem + ".3d";
+	const QString csvPath = _rootPath + "/" + stem + "_samples.csv";
+	std::vector<Sample> samples;
+	samples.reserve(SCREEN_COLOR_DIMENSION * SCREEN_COLOR_DIMENSION * SCREEN_COLOR_DIMENSION);
+	QString issue;
+	Model model;
+	QSaveFile csv(csvPath);
+	if (!csv.open(QIODevice::WriteOnly | QIODevice::Text))
+		issue = "Cannot write native RGB sample diagnostics";
+	else
+	{
+		QTextStream stream(&csv);
+		stream << "reference_r,reference_g,reference_b,capture_r,capture_g,capture_b,samples\n";
+		for (int r=0; r<SCREEN_COLOR_DIMENSION && issue.isEmpty(); ++r)
+			for (int g=0; g<SCREEN_COLOR_DIMENSION && issue.isEmpty(); ++g)
+				for (int b=0; b<SCREEN_COLOR_DIMENSION && issue.isEmpty(); ++b)
+				{
+					const auto& sample = _capturedColors->all[r][g][b];
+					const auto src = sample.getSourceRGB();
+					RGB raw{};
+					int count = 0;
+					// These are original byte triples from the identity LUT, not sample.yuv().
+					for (const auto& v : sample.getInputYUVColors())
+					{
+						raw[0] += double(v.first.x)*v.second;
+						raw[1] += double(v.first.y)*v.second;
+						raw[2] += double(v.first.z)*v.second;
+						count += v.second;
+					}
+					if (count <= 0) { issue = "Missing colour sample"; break; }
+					for (auto& channel : raw) channel /= count;
+					stream << src.x << ',' << src.y << ',' << src.z << ','
+					       << raw[0] << ',' << raw[1] << ',' << raw[2] << ',' << count << '\n';
+					for (auto& channel : raw) channel /= 255.0;
+					samples.push_back({raw, {src.x/255.0, src.y/255.0, src.z/255.0}});
+				}
+		stream.flush();
+		if (!issue.isEmpty() || stream.status() != QTextStream::Ok || !csv.commit())
+			issue = "Could not export all native RGB samples";
+	}
+	if (issue.isEmpty())
+	{
+		const bool accepted = fit(samples,model);
+		Info(_log, "Native RGB held-out PQ code RMSE {:.3f}/255 (max {:.3f}); SDR hypothesis {:.3f}; sRGB RMSE {:.3f}/255 (uncorrected {:.3f}, max {:.3f})",
+			model.pqRmse,model.pqMax,model.sdrRmse,model.rgbRmse,model.baselineRgbRmse,model.rgbMax);
+		const auto& black = samples.front().captured;
+		const auto& white = samples.back().captured;
+		Info(_log, "Native RGB reference black ({:.2f},{:.2f},{:.2f}), 200-nit reference white ({:.2f},{:.2f},{:.2f})",
+			black[0]*255,black[1]*255,black[2]*255,white[0]*255,white[1]*255,white[2]*255);
+		for (int channel=0; channel<3; ++channel)
+			Info(_log, "Native RGB affine row {:d}: {:.6f}, {:.6f}, {:.6f}, offset {:.6f}",
+				channel, model.affine[channel][0],model.affine[channel][1],model.affine[channel][2],model.affine[channel][3]);
+		if (!accepted) issue = "Native RGB validation failed; check HDR10/PQ output and capture range. Samples saved; previous LUT unchanged.";
+	}
+	if (issue.isEmpty() && !_forcedExit)
+	{
+		notifyCalibrationMessage("Building experimental native RGB HDR LUT...");
+		QSaveFile output(path);
+		if (!output.open(QIODevice::WriteOnly))
+			issue = "Cannot open native RGB LUT for writing";
+		else
+		{
+			std::vector<uint8_t> plane(PlaneBytes);
+			for (int b=0; b<256 && issue.isEmpty(); ++b)
+			{
+				if (_forcedExit) { issue = "Calibration cancelled"; break; }
+				fillPlane(model, static_cast<uint8_t>(b), plane.data());
+				if (output.write(reinterpret_cast<const char*>(plane.data()), plane.size()) != static_cast<qint64>(plane.size()))
+					issue = "Error writing native RGB LUT";
+			}
+			if (issue.isEmpty() && !_forcedExit && !output.commit()) issue = "Could not atomically save native RGB LUT";
+		}
+	}
+	// Restore normal LUT loading even after rejected/cancelled measurements.
+	if (_forcedExit && issue.isEmpty()) issue = "Calibration cancelled";
+	emit GlobalSignals::getInstance()->SignalRequestComponent(hyperhdr::Components::COMP_HDR, -1, false);
+	emit GlobalSignals::getInstance()->SignalRequestComponent(hyperhdr::Components::COMP_HDR, -1, true);
+	if (_defaultComp == hyperhdr::COMP_VIDEOGRABBER || _defaultComp == hyperhdr::COMP_FLATBUFSERVER)
+		emit GlobalSignals::getInstance()->SignalRequestComponent(_defaultComp, -1, true);
+	if (!issue.isEmpty()) { error(issue); return; }
+	Info(_log, "Native RGB LUT saved: {:s}; diagnostics: {:s}", path, csvPath);
+	notifyCalibrationFinished();
+}
+
 void LutCalibrator::calibrate()
 {
 	#ifndef NDEBUG
@@ -1640,6 +1744,11 @@ void LutCalibrator::calibrate()
 	
 	_capturedColors->finilizeBoard();
 
+	if (_nativeRgbMode > 0)
+	{
+		calibrateNativeRgb();
+		return;
+	}
 
 	sendReport(_log, "Captured colors:\r\n" +
 				generateReport(false));
diff --git a/sources/utils/FrameDecoder.cpp b/sources/utils/FrameDecoder.cpp
index e33c983..f316d8d 100644
--- a/sources/utils/FrameDecoder.cpp
+++ b/sources/utils/FrameDecoder.cpp
@@ -28,6 +28,7 @@
 
 #include <utils/FrameDecoder.h>
 #include <utils/VectorizedDecoders.h>
+#include <utils/Bgr24Decoder.h>
 #include <utils/FrameDecoderUtils.h>
 #include <base/AutomaticToneMapping.h>
 #include <utils/Logger.h>
@@ -48,6 +49,7 @@ void FrameDecoder::processImageVector(
 	// validate format
 	if (pixelFormat != PixelFormat::YUYV && pixelFormat != PixelFormat::UYVY &&
 		pixelFormat != PixelFormat::XRGB && pixelFormat != PixelFormat::RGB24 &&
+		pixelFormat != PixelFormat::BGR24 && pixelFormat != PixelFormat::RGB24_V4L2 &&
 		pixelFormat != PixelFormat::I420 && pixelFormat != PixelFormat::NV12 &&
 		pixelFormat != PixelFormat::P010 && pixelFormat != PixelFormat::MJPEG)
 	{
@@ -223,6 +225,24 @@ void FrameDecoder::processImageVector(
 		return;
 	}
 
+	// V4L2 BGR3 is packed B, G, R, with top-down scanlines. The existing
+	// RGB24 path also reads BGR bytes but expects bottom-up scanlines.
+	if (pixelFormat == PixelFormat::BGR24)
+	{
+		BGR24_DECODER::decode<Quarter, UseToneMapping>(
+			data, lineLength, _cropLeft, _cropTop, outputWidth, outputHeight,
+			lutBuffer, destMemory);
+		return;
+	}
+
+	if (pixelFormat == PixelFormat::RGB24_V4L2)
+	{
+		BGR24_DECODER::decode<Quarter, UseToneMapping, false>(
+			data, lineLength, _cropLeft, _cropTop, outputWidth, outputHeight,
+			lutBuffer, destMemory);
+		return;
+	}
+
 	// ---- RGB24 |  XRGB ---
 	if (pixelFormat == PixelFormat::RGB24 || pixelFormat == PixelFormat::XRGB)
 	{
diff --git a/sources/utils/LutLoader.cpp b/sources/utils/LutLoader.cpp
index bc93945..61a3d4d 100644
--- a/sources/utils/LutLoader.cpp
+++ b/sources/utils/LutLoader.cpp
@@ -30,6 +30,8 @@
 #include <utils/FrameDecoder.h>
 #include <utils/InternalClock.h>
 #include <QFile>
+#include <QFileInfo>
+#include <QDir>
 
 #ifdef ENABLE_ZSTD
 	#include <utils-zstd/utils-zstd.h>
@@ -47,6 +49,33 @@ void LutLoader::loadLutFile(const LoggerName& _log, PixelFormat color, const QLi
 
 	_lutBufferInit = false;
 
+	// Native Linux RGB profiles are loaded only for the matching packed format.
+	// Leave the combined RGB/YUV LUT and its compressed variant untouched.
+	if (color == PixelFormat::BGR24 || color == PixelFormat::RGB24_V4L2)
+	{
+		if (_hdrToneMappingEnabled && !files.isEmpty())
+		{
+			const QString name = color == PixelFormat::BGR24 ? "lut_native_bgr24.3d" : "lut_native_rgb24.3d";
+			const QString path = QFileInfo(files.first()).absoluteDir().filePath(name);
+			QFile native(path);
+			if (native.open(QIODevice::ReadOnly))
+			{
+				if (native.size() == LUT_FILE_SIZE)
+				{
+					_lut.resize(LUT_FILE_SIZE + LUT_MEMORY_ALIGN);
+					if (_lut.data() && native.read(reinterpret_cast<char*>(_lut.data()), LUT_FILE_SIZE) == LUT_FILE_SIZE)
+					{
+						_lutBufferInit = true;
+						if (_log.size()) Info(_log, "Loaded native RGB HDR LUT: {:s}", path);
+						return;
+					}
+				}
+				if (_log.size()) Warning(_log, "Invalid native RGB LUT; using existing combined LUT: {:s}", path);
+			}
+		}
+		color = PixelFormat::RGB24;
+	}
+
 	if (color != PixelFormat::RGB24 && color != PixelFormat::YUYV)
 	{
 		if (_log.size()) Error(_log, "Unsupported mode for loading LUT table: {:s}", (pixelFormatToString(color)));
diff --git a/tests/codec_test/bgr24_topdown_test.cpp b/tests/codec_test/bgr24_topdown_test.cpp
new file mode 100644
index 0000000..8bf5e3f
--- /dev/null
+++ b/tests/codec_test/bgr24_topdown_test.cpp
@@ -0,0 +1,80 @@
+// SPDX-License-Identifier: MIT
+// Standalone regression test for the BGR3 decoder, no Qt or capture card needed.
+#include <utils/Bgr24Decoder.h>
+#include <array>
+#include <cassert>
+#include <cstdint>
+#include <iostream>
+#include <vector>
+
+int main()
+{
+    constexpr int w = 4, h = 4, stride = 16;
+    // Last row has no padding, to check that the decoder never overreads pixels.
+    std::vector<uint8_t> input((h - 1) * stride + w * 3, 0xee);
+    std::array<uint8_t, w * h * 3> expected{};
+    for (int y = 0; y < h; ++y)
+        for (int x = 0; x < w; ++x)
+        {
+            const uint8_t r = static_cast<uint8_t>(20 + y * 40 + x);
+            const uint8_t g = static_cast<uint8_t>(70 + x * 10);
+            const uint8_t b = static_cast<uint8_t>(240 - y * 30 - x * 2);
+            input[y * stride + 3*x] = b;
+            input[y * stride + 3*x + 1] = g;
+            input[y * stride + 3*x + 2] = r;
+            expected[(y*w+x)*3] = r;
+            expected[(y*w+x)*3+1] = g;
+            expected[(y*w+x)*3+2] = b;
+        }
+
+    std::array<uint8_t, w*h*3> output{};
+    BGR24_DECODER::decode<false, false>(input.data(), stride, 0, 0, w, h, nullptr, output.data());
+    assert(output == expected);
+
+    std::array<uint8_t, 12> quarter{};
+    BGR24_DECODER::decode<true, false>(input.data(), stride, 0, 0, 2, 2, nullptr, quarter.data());
+    for (int y = 0; y < 2; ++y)
+        for (int x = 0; x < 2; ++x)
+            for (int c = 0; c < 3; ++c)
+                assert(quarter[(y*2+x)*3+c] == expected[((y*2)*w+x*2)*3+c]);
+
+    std::array<uint8_t, 12> cropped{};
+    BGR24_DECODER::decode<false, false>(input.data(), stride, 2, 1, 2, 2, nullptr, cropped.data());
+    for (int y = 0; y < 2; ++y)
+        for (int x = 0; x < 2; ++x)
+            for (int c = 0; c < 3; ++c)
+                assert(cropped[(y*2+x)*3+c] == expected[((y+1)*w+x+2)*3+c]);
+
+    std::vector<uint8_t> lut(256u*256u*256u*3u);
+    auto index = [](uint8_t r,uint8_t g,uint8_t b){
+        return (std::size_t(r) | (std::size_t(g)<<8) | (std::size_t(b)<<16))*3;
+    };
+    for (std::size_t i=0; i<expected.size(); i+=3)
+    {
+        auto at = index(expected[i],expected[i+1],expected[i+2]);
+        lut[at] = expected[i] ^ 0xff;
+        lut[at+1] = expected[i+1] ^ 0xff;
+        lut[at+2] = expected[i+2] ^ 0xff;
+    }
+    BGR24_DECODER::decode<false, true>(input.data(), stride, 0, 0, w, h, lut.data(), output.data());
+    for (std::size_t i=0; i<expected.size(); ++i) assert(output[i] == (expected[i]^0xff));
+    BGR24_DECODER::decode<true, true>(input.data(), stride, 0, 0, 2, 2, lut.data(), quarter.data());
+    for (int y=0; y<2; ++y)
+        for(int x=0; x<2; ++x)
+            for(int c=0; c<3; ++c) assert(quarter[(y*2+x)*3+c] == (expected[((y*2)*w+x*2)*3+c]^0xff));
+
+    // V4L2 RGB3, unlike legacy bottom-up RGB24, is R,G,B and top-down.
+    std::vector<uint8_t> nativeRgb=input;
+    for (int y=0;y<h;++y) for (int x=0;x<w;++x)
+        std::swap(nativeRgb[y*stride+x*3],nativeRgb[y*stride+x*3+2]);
+    BGR24_DECODER::decode<false,false,false>(nativeRgb.data(),stride,0,0,w,h,nullptr,output.data());
+    assert(output==expected);
+    BGR24_DECODER::decode<false,true,false>(nativeRgb.data(),stride,0,0,w,h,lut.data(),output.data());
+    for (std::size_t i=0;i<expected.size();++i) assert(output[i]==(expected[i]^0xff));
+
+    // Tight, one-pixel row (last byte must not be overread).
+    std::array<uint8_t,3> one{255,0,0}, rgb{};
+    BGR24_DECODER::decode<false,false>(one.data(), 3, 0, 0, 1, 1, nullptr, rgb.data());
+    assert((rgb == std::array<uint8_t,3>{0,0,255}));
+    std::cout << "PASS: BGR24 top-down order, RGB conversion, padded strides, crop, quarter mode and LUT\n";
+}
diff --git a/tests/codec_test/native_rgb_calibration_test.cpp b/tests/codec_test/native_rgb_calibration_test.cpp
new file mode 100644
index 0000000..6d66423
--- /dev/null
+++ b/tests/codec_test/native_rgb_calibration_test.cpp
@@ -0,0 +1,54 @@
+// SPDX-License-Identifier: MIT
+#include <lut-calibrator/NativeRgbCalibration.h>
+#include <cassert>
+#include <iostream>
+#include <iomanip>
+using namespace NativeRgbCalibration;
+
+static std::vector<Sample> generate(int mode) {
+    std::vector<Sample> out;
+    for(int r=0;r<=16;++r) for(int g=0;g<=16;++g) for(int b=0;b<=16;++b) {
+        RGB ref{std::min(r*16,255)/255.0,std::min(g*16,255)/255.0,std::min(b*16,255)/255.0};
+        RGB c=expectedPq(ref);
+        if(mode==1) for(auto& x:c) x=(16+219*x)/255;
+        if(mode==2) c=ref;
+        if(mode==3) std::swap(c[0],c[2]);
+        if(mode==4) c={0.3,0.3,0.3};
+        if(mode==5) c={0.90*c[0]+0.015*c[1]+0.026,0.91*c[1]+0.02*c[2]+0.025,0.89*c[2]+0.02*c[0]+0.029};
+        if(mode==6) for(auto& x:c) x=std::min(x,0.24);
+        for(auto& x:c) x=std::round(clip(x)*255)/255;
+        out.push_back({c,ref});
+    }
+    return out;
+}
+int main() {
+    assert(std::abs(pqDecode(pqEncode(200))-200)<1e-7);
+    assert(std::abs(pqDecode(pqEncode(1000))-1000)<1e-6);
+    assert(std::abs(pqEncode(100)-0.5080784)<1e-6);
+    for(int mode=0;mode<=6;++mode) {
+        Model m; auto s=generate(mode); bool ok=fit(s,m);
+        bool expected=mode==0||mode==1||mode==5;
+        std::cout<<"case "<<mode<<": "<<(ok?"accepted":"rejected")
+            <<", PQ RMSE "<<m.pqRmse<<", SDR RMSE "<<m.sdrRmse
+            <<", RGB RMSE "<<m.rgbRmse<<", uncorrected "<<m.baselineRgbRmse<<std::endl;
+        assert(ok==expected);
+        if(ok) {
+            auto black=mapByte(m,uint8_t(std::round(s.front().captured[0]*255)),uint8_t(std::round(s.front().captured[1]*255)),uint8_t(std::round(s.front().captured[2]*255)));
+            assert(black[0]<3&&black[1]<3&&black[2]<3);
+            auto gray=s.back();
+            auto white=mapByte(m,uint8_t(std::round(gray.captured[0]*255)),uint8_t(std::round(gray.captured[1]*255)),uint8_t(std::round(gray.captured[2]*255)));
+            assert(white[0]>=250&&white[1]>=250&&white[2]>=250);
+            if(mode==1) assert(m.rgbRmse<m.baselineRgbRmse);
+        }
+    }
+    Model m; assert(fit(generate(0),m));
+    std::vector<uint8_t> lut(LutBytes);
+    // Exercise complete LUT generation and verify byte order and boundaries.
+    for(int b=0;b<256;++b) fillPlane(m,uint8_t(b),lut.data()+std::size_t(b)*PlaneBytes);
+    for(int b: {0,16,140,255}) for(int g: {0,21,170,255}) for(int r: {0,40,190,255}) {
+        auto result=mapByte(m,uint8_t(r),uint8_t(g),uint8_t(b));
+        std::size_t i=(std::size_t(r)|(std::size_t(g)<<8)|(std::size_t(b)<<16))*3;
+        for(int c=0;c<3;++c) assert(lut[i+c]==result[c]);
+    }
+    std::cout<<"PASS: native HDR10 fit, limited/full signal, validation rejection and whole 48 MiB LUT indexing"<<std::endl;
+}
HYPERHDR_NATIVE_RGB_PATCH
if git apply --check "$PATCH"; then
    git apply "$PATCH"
elif git apply --reverse --check "$PATCH"; then
    echo "Experimental patch is already applied."
else
    echo "ERROR: patch does not match checkout. No patch applied."
    exit 1
fi

echo "Running independent native RGB decoder and calibration checks..."
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude \
    tests/codec_test/bgr24_topdown_test.cpp -o bgr24-topdown-selftest
./bgr24-topdown-selftest
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude \
    tests/codec_test/native_rgb_calibration_test.cpp -o native-rgb-calibration-selftest
./native-rgb-calibration-selftest

echo "Building experimental release; this may take a while on the Pi 4."
# Disable optional CEC support for this test build to avoid extra build dependencies.
# System-installed HyperHDR remains unchanged.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DPLATFORM=rpi -DENABLE_V4L2=ON -DENABLE_CEC=OFF
cmake --build build --parallel "$JOBS"
test -x "$SRC/build/bin/hyperhdr"

echo "BUILD COMPLETE: $SRC/build/bin/hyperhdr"
echo "No system HyperHDR binaries or service files were replaced."
echo "Next: bash $0 --run"
