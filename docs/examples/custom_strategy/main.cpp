// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0
#include <alpaka/alpaka.hpp>

#include <alpakaTune/alpakaTune.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

using Index = alpaka::Vec<std::uint32_t, 1u>;
inline constexpr auto batchSize = ALPAKA_TUNE_TUNABLE("batchSize");

struct AddOne
{
    ALPAKA_FN_ACC void operator()(
        alpaka::onAcc::concepts::Acc auto const& acc,
        alpaka::concepts::IMdSpan auto input,
        alpaka::concepts::IMdSpan auto output,
        Index extent,
        std::convertible_to<std::uint32_t> auto batch) const
    {
        auto const size = static_cast<std::uint32_t>(batch);
        for(auto start : alpaka::onAcc::makeIdxMap(
                acc,
                alpaka::onAcc::worker::threadsInGrid,
                alpaka::IdxRange{Index{0u}, extent, Index{size}}))
            for(auto index = start.x(); index < start.x() + size && index < extent.x(); ++index)
                output[index] = input[index] + 1u;
    }
};

// [strategy-begin]
/** Measures the neighbours of the best configuration found so far. */
class HillClimb final : public alpakaTune::ParameterStrategy
{
public:
    explicit HillClimb(alpakaTune::StrategySetup const& setup) : m_random(setup.seed)
    {
        // The option "start" chooses where the climb begins: at the middle choice
        // of every dimension, or at the first one.
        auto const start = setup.options.find("start");
        auto const where = start == setup.options.end() ? std::string{"middle"} : start->second;
        if(where != "middle" && where != "first")
            throw std::invalid_argument{"hill_climb: option start must be middle or first, not " + where};
        for(auto const& dimension : setup.problem.dimensions)
            m_best.push_back(
                where == "first" ? 0.0f : coordinate((dimension.cardinality - 1u) / 2u, dimension.cardinality));
    }

    [[nodiscard]] auto recommend(alpakaTune::StrategyContext const& context)
        -> alpakaTune::ParameterConfiguration override
    {
        if(m_awaiting)
        {
            // A proposal is measured several times; repeat it until its record is complete.
            auto const proposed = context.runtimeFor(m_proposal);
            if(!proposed || !proposed->isFinished())
                return m_proposal;
            if(auto const best = context.runtimeFor(m_best); !best || proposed->seconds < best->seconds)
            {
                m_best = m_proposal;
                ++m_improvements;
            }
        }
        m_proposal = m_best;
        if(context.runtimeFor(m_best))
        {
            // Step to the next or previous choice of one dimension.
            auto const sizes = context.parameterSizes();
            auto const dimension = std::uniform_int_distribution<std::size_t>{0u, sizes.size() - 1u}(m_random);
            auto const step = std::bernoulli_distribution{}(m_random) ? 1.0f : -1.0f;
            m_proposal[dimension]
                = std::clamp(m_best[dimension] + step * coordinate(1u, sizes[dimension]), 0.0f, 1.0f);
        }
        return m_proposal;
    }

    void recommendationResult(
        alpakaTune::ParameterConfiguration const&,
        alpakaTune::RecommendationDisposition disposition) override
    {
        // Only an accepted proposal is measured; a rejected one is forgotten.
        m_awaiting = disposition == alpakaTune::RecommendationDisposition::scheduled
                     || disposition == alpakaTune::RecommendationDisposition::activeDuplicate;
    }

    /** The best point is all a later run needs to continue the climb. */
    [[nodiscard]] auto saveState() const -> std::string override
    {
        auto text = std::ostringstream{};
        for(auto const value : m_best)
            text << value << ' ';
        return text.str();
    }

    [[nodiscard]] auto restoreState(std::string_view state) -> bool override
    {
        auto text = std::istringstream{std::string{state}};
        auto restored = alpakaTune::ParameterConfiguration{};
        for(float value{}; text >> value;)
            restored.push_back(value);
        if(restored.size() != m_best.size())
            return false;
        m_best = std::move(restored);
        return true;
    }

    [[nodiscard]] auto status() const -> std::string override
    {
        return std::to_string(m_improvements) + " improvements";
    }

private:
    /** Normalized coordinate of a choice index. */
    [[nodiscard]] static auto coordinate(std::size_t index, std::size_t cardinality) -> float
    {
        return cardinality > 1u ? static_cast<float>(index) / static_cast<float>(cardinality - 1u) : 0.0f;
    }

    std::mt19937_64 m_random;
    alpakaTune::ParameterConfiguration m_best;
    alpakaTune::ParameterConfiguration m_proposal;
    bool m_awaiting{false};
    std::size_t m_improvements{};
};

// [strategy-end]

int main(int argc, char** argv)
{
    auto device
        = alpaka::onHost::makeDeviceSelector(alpaka::onHost::DeviceSpec{alpaka::api::host, alpaka::deviceKind::cpu})
              .makeDevice(0u);
    auto queue = device.makeQueue(alpaka::queueKind::nonBlocking, alpaka::timing::enabled);
    constexpr Index extent{262147u};
    auto deviceInput = alpaka::onHost::alloc<std::uint32_t>(device, extent);
    auto deviceResult = alpaka::onHost::allocLike(device, deviceInput);
    alpaka::onHost::fill(queue, deviceInput, 42u);
    auto frame = alpaka::onHost::FrameSpec{Index{4u}, Index{256u}, alpaka::exec::cpuSerial};

    // [select-begin]
    auto const makeHillClimb
        = [](alpakaTune::StrategySetup const& setup) { return std::make_unique<HillClimb>(setup); };
    // A registered strategy can be named in YAML: `tuning.strategy: hill_climb`.
    alpakaTune::registerStrategy("hill_climb", makeHillClimb);

    auto config = alpakaTune::TunerConfig{};
    if(argc == 2)
    {
        config = alpakaTune::TunerConfig::fromYaml(argv[1]);
    }
    else
    {
        // Without a YAML file, select the strategy and its options in code.
        config.selection = alpakaTune::SelectionPolicy::fixed;
        config.runsPerCandidate = config.minimumRunsPerCandidate = 3u;
        config.maximumExecutions = 300u;
        config.useStrategy("hill_climb", makeHillClimb, {{"start", "first"}});
    }

    auto const batchSizes = alpakaTune::RVals{8u, 16u, 32u, 64u, 128u, 256u, 512u, 1024u};
    auto tuner = alpakaTune::makeTuner(config, alpakaTune::TunableBundle{batchSize(batchSizes)}, device, "add-one");
    // [select-end]

    // The climb ends when the tuner has rejected enough proposals in a row:
    // every neighbour of the best point is measured.
    while(!tuner.completed() && tuner.launchCount() < 300u)
        tuner.enqueue(queue, frame, AddOne{}, deviceInput.getMdSpan(), deviceResult.getMdSpan(), extent, batchSize);
    alpaka::onHost::wait(queue);
    if(!tuner.completed())
        throw std::runtime_error{"The hill climb did not complete."};

    auto const info = tuner.info();
    std::cout << tuner.launchCount() << " launches measured " << info.measuredCandidateCount << " of "
              << info.candidateCount << " batch sizes\n"
              << "Best batch size: " << batchSizes.at(tuner.bestCandidateIndex()) << '\n'
              << "Strategy: " << info.strategyStatus.value_or("no status") << '\n';
}
