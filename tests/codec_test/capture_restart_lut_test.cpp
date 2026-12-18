// Standalone regression checks for calibration LUT installation and
// V4L2 buffer ownership across queued frame callbacks and stream restarts.
#include <grabber/linux/v4l2/FrameOwnership.h>
#include <utils/CalibrationLutPolicy.h>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <vector>

struct TestBuffer
{
    std::vector<std::uint8_t> storage;
    bool failAllocation = false;
    std::size_t size() const { return storage.size(); }
    std::uint8_t* data() { return storage.empty() ? nullptr : storage.data(); }
    const std::uint8_t* data() const { return storage.empty() ? nullptr : storage.data(); }
    void resize(std::size_t n) { if (!failAllocation) storage.resize(n); }
};

int main()
{
    V4L2Capture::FrameOwnership owned;
    owned.reset(3);
    assert(!owned.claim(3, 0));
    assert(owned.claim(0, 0)); // source frame zero is valid
    assert(!owned.claim(0, 1));
    assert(owned.complete(0, 0));
    assert(!owned.complete(0, 0)); // duplicate completion

    assert(owned.claim(1, 10));
    assert(owned.claim(2, 11));
    assert(owned.release(1)); // HDR reload: requeue once after joining
    assert(owned.release(2));
    assert(!owned.release(2));
    assert(owned.claim(1, 12));
    assert(!owned.complete(1, 10)); // stale queued callback after HDR change
    assert(!owned.claim(1, 13)); // cannot clear the new assignment
    assert(owned.complete(1, 12));

    assert(owned.claim(0, 20));
    assert(owned.release(0)); // STREAMOFF: kernel takes old buffer back
    assert(owned.claim(0, 21));
    assert(!owned.complete(0, 20)); // callback from previous device stream
    assert(owned.complete(0, 21));
    assert(!owned.complete(99, 21)); // out-of-range completion

    using namespace CalibrationLutPolicy;
    assert(!required(false, false));
    assert(required(true, false));
    assert(required(false, true));
    assert(required(true, true));

    TestBuffer input, destination;
    assert(install(destination, static_cast<TestBuffer*>(nullptr)) == InstallResult::InvalidInput);
    input.resize(48);
    assert(install(destination, &input) == InstallResult::InvalidInput);
    assert(destination.size() == 0);
    input.resize(Bytes);
    input.storage.front() = 0x12;
    input.storage[Bytes / 2] = 0x34;
    input.storage.back() = 0x56;
    destination.failAllocation = true;
    assert(install(destination, &input) == InstallResult::AllocationFailed);
    destination.failAllocation = false;
    assert(install(destination, &input) == InstallResult::Installed);
    assert(destination.size() == Bytes + Padding);
    assert(destination.storage.front() == 0x12);
    assert(destination.storage[Bytes / 2] == 0x34);
    assert(destination.storage[Bytes - 1] == 0x56);
    for (std::size_t i = Bytes; i < Bytes + Padding; ++i)
        assert(destination.storage[i] == 0);
    input.storage.front() = 0xab;
    destination.storage[Bytes] = 0xcd;
    assert(install(destination, &input) == InstallResult::Installed);
    assert(destination.storage.front() == 0xab && destination.storage[Bytes] == 0);

    std::cout << "PASS: stale/duplicate frame completion, HDR reload, stream restart, LUT policy and padded installation\n";
}
