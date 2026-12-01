// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0
#include <alpaka/alpaka.hpp>

#include <alpakaTune/alpakaTune.hpp>

#include <cstddef>
#include <cstdint>

// A basic example kernel for demonstration: increment each buffer element.
struct Increment
{
    ALPAKA_FN_ACC void operator()(alpaka::onAcc::concepts::Acc auto const& acc, alpaka::concepts::IMdSpan auto values)
        const
    {
        for(auto index : alpaka::onAcc::makeIdxMap(
                acc,
                alpaka::onAcc::worker::threadsInGrid,
                alpaka::IdxRange{values.getExtents()}))
            ++values[index];
    }
};

int main()
{
    // Visit every enabled device/executor combination supported by alpaka.
    return alpaka::onHost::executeForEach(
        [](alpaka::concepts::BackendSpec auto const& backend)
        {
            auto selector = alpaka::onHost::makeDeviceSelector(alpaka::onHost::DeviceSpec{backend});
            auto executor = alpaka::getExecutor(backend);
            for(std::uint32_t index = 0u; index < selector.getDeviceCount(); ++index)
            {
                auto device = selector.makeDevice(index);
                // Use a timing-enabled queue for runtime measurements.
                auto queue = device.makeQueue(alpaka::queueKind::nonBlocking, alpaka::timing::enabled);
                // Allocate one buffer on this device and initialize it to zero.
                auto values = alpaka::onHost::alloc<std::uint32_t>(device, alpaka::Vec{1024u});
                alpaka::onHost::fill(queue, values, 0u);
                // Derive the launch specification for this device and executor.
                auto frame = alpaka::onHost::getFrameSpec(device, executor, values.getExtents());
                // Generate frame counts and extents with the same logical coverage.
                auto launchChoices = alpakaTune::makeAutomaticLaunchTuning(frame);
                // Create a tuner instance based on a default config for these launch choices
                auto tuner = alpakaTune::makeTuner(alpakaTune::TunableBundle{launchChoices}, device);
                // Select a launch shape on each call; timings guide later choices.
                for(std::size_t step = 0u; step < 100u; ++step)
                    /* Tuner::enqueue mirrors the familiar alpaka syntax.
                     * The kernel is executed once on each step.
                     * The tuner instance holds a state which tracks the tuning process. */
                    tuner.enqueue(queue, frame, alpaka::KernelBundle{Increment{}, values.getMdSpan()});
                // Finish queued work before the buffer is destroyed.
                alpaka::onHost::wait(queue);
            }
            return 0;
        },
        alpaka::onHost::allBackends(alpaka::onHost::enabledDeviceSpecs, alpaka::exec::enabledExecutors));
}
