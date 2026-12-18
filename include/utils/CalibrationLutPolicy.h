#pragma once

#include <cstddef>
#include <cstring>

namespace CalibrationLutPolicy
{
constexpr std::size_t Bytes = 256u * 256u * 256u * 3u;
constexpr std::size_t Padding = 64u;

// Network RGB input requires a LUT only when HDR mapping is enabled.
// Network NV12 input always needs a YUV conversion LUT, even without HDR.
constexpr bool required(bool hdrEnabled, bool yuvInput)
{
    return hdrEnabled || yuvInput;
}

constexpr bool valid(const void* data, std::size_t size)
{
    return data != nullptr && size == Bytes;
}

enum class InstallResult { Installed, InvalidInput, AllocationFailed };

// Buffer is MemoryBuffer<uint8_t> in production. Keep the decoder's
// padding allocated and initialized; an identity LUT is exactly one plane.
template<class Buffer>
InstallResult install(Buffer& destination, const Buffer* source)
{
    if (source == nullptr || !valid(source->data(), source->size()))
        return InstallResult::InvalidInput;
    if (destination.size() < Bytes + Padding || destination.data() == nullptr)
    {
        // MemoryBuffer::resize is a no-op if the recorded size already
        // matches, even after an allocation failure.
        if (destination.data() == nullptr && destination.size() != 0)
            destination.resize(0);
        destination.resize(Bytes + Padding);
    }
    if (destination.data() == nullptr)
        return InstallResult::AllocationFailed;
    std::memcpy(destination.data(), source->data(), Bytes);
    std::memset(destination.data() + Bytes, 0, Padding);
    return InstallResult::Installed;
}
}
