/* AutomaticToneMapping.cpp
*
*  MIT License
*
*  Copyright (c) 2020-2026 awawa-dev
*
*  Project homesite: https://github.com/awawa-dev/HyperHDR
*
*  Permission is hereby granted, free of charge, to any person obtaining a copy
*  of this software and associated documentation files (the "Software"), to deal
*  in the Software without restriction, including without limitation the rights
*  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
*  copies of the Software, and to permit persons to whom the Software is
*  furnished to do so, subject to the following conditions:
*
*  The above copyright notice and this permission notice shall be included in all
*  copies or substantial portions of the Software.

*  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
*  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
*  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
*  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
*  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
*  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
*  SOFTWARE.
 */

#ifndef PCH_ENABLED
#endif

#include <utils/GlobalSignals.h>
#include <utils/InternalClock.h>
#include <base/AutomaticToneMapping.h>
#include <utils/Logger.h>
#include <utils/NativeRgbToneMapping.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#define DEFAULT_GRACEFUL_TIMEOUT 10

AutomaticToneMapping::AutomaticToneMapping() :
	_enabled(false),
	_timeInSec(30),
	_timeToDisableInMSec(500),
	_config{},
	_running{},
	_triggered(false),
	_modeSDR(true),
	_startedTime(0),
	_endingTime(0),
	_log("AUTOTONEMAPPING")
{
	const char* diagnostic = std::getenv("HYPERHDR_NATIVE_RGB_DIAGNOSTICS");
	_nativeDiagnosticOnly = diagnostic != nullptr && std::strcmp(diagnostic, "1") == 0;
}

AutomaticToneMapping* AutomaticToneMapping::prepare()
{
	if (_enabled)
	{		
		return this;
	}
	else
	{
		return nullptr;
	}
}

void AutomaticToneMapping::resetDetection()
{
	_startedTime = 0;
	_endingTime = 0;
	_running = _config;
	_triggered = false;
}

void AutomaticToneMapping::scanNativeRgb(const uint8_t* data, int size, int width, int height,
	int stride, bool bgr, bool actualHdr)
{
	if (!nativeRgbMonitoring())
		return;

	const auto sample = NativeRgbToneMapping::scan(data, size, width, height, stride, bgr, _nativeScanPhase++);
	if (!sample.hasSignal)
	{
		++_nativeDiagnostic.blank;
		countNativeTimerReset(true, true);
		resetDetection();
		logNativeDiagnostic(actualHdr);
		return;
	}

	const bool yExceeded = sample.maximum.y > _config.y;
	const bool uExceeded = sample.maximum.u > _config.u;
	const bool vExceeded = sample.maximum.v > _config.v;
	const bool exceeded = yExceeded || uExceeded || vExceeded;
	auto& d = _nativeDiagnostic;
	d.last = {sample.maximum.y, sample.maximum.u, sample.maximum.v};
	d.peak.y = std::max(d.peak.y, d.last.y);
	d.peak.u = std::max(d.peak.u, d.last.u);
	d.peak.v = std::max(d.peak.v, d.last.v);
	d.hitY += yExceeded;
	d.hitU += uExceeded;
	d.hitV += vExceeded;
	d.above += exceeded;
	d.below += !exceeded;
	countNativeTimerReset(exceeded, !exceeded);

	// Use the existing thresholds and hysteresis on the raw source codes.
	// This is a scene heuristic, not HDMI HDR metadata.
	if (_enabled)
	{
		checkY(sample.maximum.y);
		checkU(sample.maximum.u);
		checkV(sample.maximum.v);
		finilize();
	}
	logNativeDiagnostic(actualHdr);
}

void AutomaticToneMapping::countNativeTimerReset(bool resetOn, bool resetOff)
{
	if (!_enabled)
		return;
	if (resetOn && _modeSDR && _startedTime != 0)
		++_nativeDiagnostic.resetOn;
	if (resetOff && !_modeSDR && _endingTime != 0)
		++_nativeDiagnostic.resetOff;
}

void AutomaticToneMapping::skipNativeRgb(bool shortFrame, bool actualHdr)
{
	if (!nativeRgbMonitoring())
		return;

	if (shortFrame)
		++_nativeDiagnostic.shortFrames;
	else
		++_nativeDiagnostic.paused;
	countNativeTimerReset(true, true);
	resetDetection();
	logNativeDiagnostic(actualHdr);
}

void AutomaticToneMapping::logNativeDiagnostic(bool actualHdr)
{
	auto& d = _nativeDiagnostic;
	const int64_t now = InternalClock::now();
	if (d.startMs == 0 || d.startMs > now)
		d.startMs = now;
	if (now - d.startMs < 2000)
		return;

	const int64_t onElapsed = (_modeSDR && _startedTime > 0)
		? std::clamp<int64_t>(now / 1000 - _startedTime, 0, _timeInSec) : 0;
	const int64_t offElapsed = (!_modeSDR && _endingTime > 0)
		? std::clamp<int64_t>(now - _endingTime, 0, _timeToDisableInMSec) : 0;

	// A frame which itself triggers switching can show different actual and
	// detector states until the requested component change has been delivered.
	Info(_log, "Native RGB diagnostic: HDR at sample={:s}, detector={:s}; "
		"last Y/U/V={:d}/{:d}/{:d}, peak={:d}/{:d}/{:d}, limits={:d}/{:d}/{:d}; "
		"frames under={:d}, over={:d}, blank={:d}, short={:d}, paused={:d}; "
		"hits Y/U/V={:d}/{:d}/{:d}; ON={:d}/{:d}s OFF={:d}/{:d}ms; resets ON/OFF={:d}/{:d}",
		actualHdr ? "ON" : "OFF", !_enabled ? "monitor-only" : (_modeSDR ? "SDR" : "HDR"),
		d.last.y, d.last.u, d.last.v, d.peak.y, d.peak.u, d.peak.v,
		_config.y, _config.u, _config.v,
		d.below, d.above, d.blank, d.shortFrames, d.paused,
		d.hitY, d.hitU, d.hitV, onElapsed, _timeInSec, offElapsed,
		_timeToDisableInMSec, d.resetOn, d.resetOff);
	d = {};
	d.startMs = now;
}

void AutomaticToneMapping::scan_YUYV(int width, uint8_t* currentSourceY)
{
	auto checkRange = [&]() -> bool {
		const uint32_t limYlo = _running.y;       // 0x00'00'00'FF
		const uint32_t limYhi = _running.y << 16; // 0x00'FF'00'00
		const uint32_t limU = _running.u << 8;    // 0x00'00'FF'00
		const uint32_t limV = _running.v << 24;   // 0xFF'00'00'00
		for (const uint8_t* end = currentSourceY + width * 2; currentSourceY < end; currentSourceY += 4) {
			if (uint32_t yuyv = *reinterpret_cast<uint32_t*>(currentSourceY); (yuyv & 0x00'00'00'FF) > limYlo || (yuyv & 0x00'FF'00'00) > limYhi ||
																			  (yuyv & 0x00'00'FF'00) > limU   || (yuyv & 0xFF'00'00'00) > limV)
			{
				_running.y = std::max(std::max(currentSourceY[0], currentSourceY[2]), _running.y);
				_running.u = std::max(currentSourceY[1], _running.u);
				_running.v = std::max(currentSourceY[3], _running.v);
				return true;
			}
		}
		return false;
	};

	_triggered = _triggered || checkRange();
};

void AutomaticToneMapping::scan_Y_UV_8(int width, uint8_t* currentSourceY, uint8_t* currentSourceUV)
{
	auto checkRange = [&]() -> bool {
		const uint32_t limYlo = _running.y;       // 0x00'00'00'FF
		const uint32_t limYhi = _running.y << 16; // 0x00'FF'00'00
		const uint32_t limUlo = _running.u;       // 0x00'00'00'FF
		const uint32_t limUhi = _running.u << 16; // 0x00'FF'00'00
		const uint32_t limVlo = _running.v << 8;  // 0x00'00'FF'00
		const uint32_t limVhi = _running.v << 24; // 0xFF'00'00'00

		for (const uint8_t* end = currentSourceY + width;   currentSourceY < end; currentSourceY += 4)
			if (uint32_t y = *reinterpret_cast<uint32_t*>(currentSourceY); (y & 0x00'00'00'FF) > limYlo || (y & 0x00'FF'00'00) > limYhi)
			{
				_running.y = std::max(currentSourceY[0], currentSourceY[2]);
				return true;
			}

		for (const uint8_t* end = currentSourceUV + width / 2; currentSourceUV < end; currentSourceUV += 4)
			if (uint32_t uv = *reinterpret_cast<uint32_t*>(currentSourceUV); (uv & 0x00'00'00'FF) > limUlo || (uv & 0x00'FF'00'00) > limUhi ||
																			 (uv & 0x00'00'FF'00) > limVlo || (uv & 0xFF'00'00'00) > limVhi)
			{
				_running.u = std::max(std::max(currentSourceUV[0], currentSourceUV[2]), _running.u);
				_running.v = std::max(std::max(currentSourceUV[1], currentSourceUV[3]), _running.v);
				return true;
			}
		return false;
	};

	_triggered = _triggered || checkRange();
}

void AutomaticToneMapping::scan_Y_UV_16(int width, uint8_t* currentSourceY, uint8_t* currentSourceUV)
{
	auto checkRange = [&]() -> bool {
		const uint32_t limYlo = _running.y << 8;  // 0x00'00'FF'00
		const uint32_t limYhi = _running.y << 24; // 0xFF'00'00'00
		const uint32_t limU = _running.u << 8;    // 0x00'00'FF'00
		const uint32_t limV = _running.v << 24;   // 0xFF'00'00'00

		for (const uint8_t* end = currentSourceY + 2 * width; currentSourceY < end; currentSourceY += 4)
			if (uint32_t y = *reinterpret_cast<uint32_t*>(currentSourceY); (y & 0x00'00'FF'00) > limYlo || (y & 0xFF'00'00'00) > limYhi)
			{
				_running.y = std::max(currentSourceY[1], currentSourceY[3]);
				return true;
			}

		for (const uint8_t* end = currentSourceUV + width; currentSourceUV < end; currentSourceUV += 4)
			if (uint32_t uv = *reinterpret_cast<uint32_t*>(currentSourceUV); (uv & 0x00'00'FF'00) > limU || (uv & 0xFF'00'00'00) > limV)
			{
				_running.u = std::max(currentSourceUV[1], _running.u);
				_running.v = std::max(currentSourceUV[3], _running.v);
				return true;
			}
		return false;
	};

	_triggered = _triggered || checkRange();
}

void AutomaticToneMapping::finilize()
{
	if (_enabled)
	{
		bool triggered = (_config.y != _running.y || _config.u != _running.u || _config.v != _running.v) || _triggered;

		if (triggered && !_modeSDR)
		{
			auto now = InternalClock::now();
			if (_endingTime == 0 || _endingTime > now)
			{
				_endingTime = now;
			}
			else if (_endingTime + _timeToDisableInMSec <= now)
			{
				QString message = "Tone mapping OFF triggered by: ";
				if (_config.y != _running.y)
					message += QString(" Y threshold (%1), ").arg(_running.y);
				if (_config.u != _running.u)
					message += QString(" U threshold (%1), ").arg(_running.u);
				if (_config.v != _running.v)
					message += QString(" V threshold (%1), ").arg(_running.v);
				if (_triggered)
					message += QString(" trigger flag, ");
				Info(_log, "{:s} after {:d} ms", (message), now - _endingTime);


				_modeSDR = true;
				emit GlobalSignals::getInstance()->SignalRequestComponent(hyperhdr::Components::COMP_HDR, -1, false);
			}
		}
		else if (!triggered && _modeSDR)
		{
			auto now = InternalClock::now() / 1000;
			if (_startedTime == 0 || _startedTime > now)
			{
				_startedTime = now;
			}
			else if (_startedTime + _timeInSec <= now)
			{
				_modeSDR = false;
				Info(_log, "Tone mapping ON triggered after {:d} sec", now - _startedTime);
				emit GlobalSignals::getInstance()->SignalRequestComponent(hyperhdr::Components::COMP_HDR, -1, true);
			}
		}

		if (!triggered)
		{
			_endingTime = 0;
		}
		else
		{
			_startedTime = 0;
		}

		_running = _config;
		_triggered = false;
	}
}

void AutomaticToneMapping::setConfig(bool enabled, const ToneMappingThresholds& newConfig, int timeInSec, int timeToDisableInMSec)
{
	_enabled = enabled;
	_config = newConfig;
	_timeInSec = timeInSec;
	_timeToDisableInMSec = timeToDisableInMSec;
	_nativeDiagnostic = {};
	resetDetection();
	Info(_log, "Enabled: {:s}, time to enable: {:d}s, time to disable: {:d}ms, thresholds: {{ {:d}, {:d}, {:d}}}", (enabled) ? "yes" : "no", _timeInSec, _timeToDisableInMSec, _config.y, _config.u, _config.v);
}

void AutomaticToneMapping::setToneMapping(bool enabled)
{
	Info(_log, "Tone mapping is currently: {:s}", (enabled) ? "enabled" : "disabled");
	_modeSDR = !enabled;
	_startedTime = 0;
	_endingTime = 0;
}


