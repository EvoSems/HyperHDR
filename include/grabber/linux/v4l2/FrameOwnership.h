#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace V4L2Capture
{
// Only the grabber thread accesses this state. A worker's completion can be
// queued across a Stop/Start, so worker index alone is not a buffer identity.
class FrameOwnership
{
public:
    void reset(std::size_t workers) { _frames.assign(workers, std::nullopt); }

    bool claim(std::size_t worker, std::uint64_t frame)
    {
        if (worker >= _frames.size() || _frames[worker])
            return false;
        _frames[worker] = frame;
        return true;
    }

    bool complete(std::size_t worker, std::uint64_t frame)
    {
        if (worker >= _frames.size() || !_frames[worker] || *_frames[worker] != frame)
            return false;
        _frames[worker].reset();
        return true;
    }

    // Called only after the workers have been joined. A later queued
    // completion for the released frame must not touch the new assignment.
    bool release(std::size_t worker)
    {
        if (worker >= _frames.size() || !_frames[worker])
            return false;
        _frames[worker].reset();
        return true;
    }

private:
    std::vector<std::optional<std::uint64_t>> _frames;
};
}
