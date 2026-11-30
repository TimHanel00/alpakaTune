// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0

#include <alpaka/alpaka.hpp>

#include <alpakaTune/alpakaTune.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace
{
    using Catch::Matchers::ContainsSubstring;
    using Vec = alpaka::Vec<std::size_t, 1u>;

    inline constexpr auto level = ALPAKA_TUNE_TUNABLE("level");

    struct Kernel
    {
        ALPAKA_FN_ACC void operator()(auto const&, auto const&...) const
        {
        }
    };

    auto hostDevice()
    {
        return alpaka::onHost::makeDeviceSelector(
                   alpaka::onHost::DeviceSpec{alpaka::api::host, alpaka::deviceKind::cpu})
            .makeDevice(0u);
    }

    /** Load a fixed-selection policy that names the learned strategy in YAML. */
    auto learnedConfig(std::string const& options)
    {
        auto const path = std::filesystem::temp_directory_path() / "alpakaTune-learned-tuner-test.yaml";
        {
            auto output = std::ofstream{path};
            output << "schema_version: 4\ntuning:\n  selection: fixed\n  runs_per_candidate: 1\n"
                      "  maximum_executions: 1000\n  strategy: learned_hybrid\n"
                   << options;
        }
        auto config = alpakaTune::TunerConfig::fromYaml(path);
        std::filesystem::remove(path);
        return config;
    }
} // namespace

TEST_CASE("including alpakaTune registers the learned-hybrid strategy", "[learned-hybrid]")
{
    auto const names = alpakaTune::registeredStrategyNames();
    CHECK(std::ranges::find(names, std::string{"learned_hybrid"}) != names.end());
    auto const config = learnedConfig("");
    CHECK(config.strategy == alpakaTune::StrategyKind::custom);
    CHECK(config.selectedStrategyName() == "learned_hybrid");
}

TEST_CASE("without a model the learned strategy reports its fallback and still explores", "[learned-hybrid]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const frame = alpaka::onHost::FrameSpec{Vec{1u}, Vec{1u}, alpaka::exec::cpuSerial};
    auto tuner = alpakaTune::makeTuner(
        learnedConfig(
            "  strategy_options:\n    model: /nonexistent/model.atml\n    candidate_pool_size: 8\n"
            "    candidate_batch_size: 4\n"),
        alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8, 16})},
        device,
        alpakaTune::customMetric("cost"));
    for(std::size_t run = 0u; run < 200u && !tuner.completed(); ++run)
    {
        tuner.enqueue(queue, frame, alpaka::KernelBundle{Kernel{}, level});
        tuner.provideMetric(1.0 + static_cast<double>(tuner.lastConfig().candidateIndex));
    }
    alpaka::onHost::wait(queue);

    REQUIRE(tuner.completed());
    auto const info = tuner.info();
    CHECK(info.strategyStatus == std::optional<std::string>{"fallback_artifact_unavailable"});
    // The random fallback keeps proposing until every candidate is measured.
    CHECK(info.measuredCandidateCount == 4u);
    CHECK(tuner.bestCandidateIndex() == 0u);
    auto const* learned = dynamic_cast<alpakaTune::LearnedHybridStrategy const*>(tuner.strategy());
    REQUIRE(learned != nullptr);
    CHECK(learned->artifactLoadStatus() == alpakaTune::LearnedModelLoadStatus::fileNotFound);
    CHECK(learned->candidatePoolCapacity() == 8u);
    CHECK(learned->candidateBatchSize() == 4u);
}

TEST_CASE("the learned strategy rejects options it does not know", "[learned-hybrid]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const frame = alpaka::onHost::FrameSpec{Vec{1u}, Vec{1u}, alpaka::exec::cpuSerial};
    auto launchWith = [&](std::string const& options)
    {
        auto tuner = alpakaTune::makeTuner(
            learnedConfig(options),
            alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8, 16})},
            device,
            alpakaTune::customMetric("cost"));
        tuner.enqueue(queue, frame, alpaka::KernelBundle{Kernel{}, level});
    };
    CHECK_THROWS_WITH(
        launchWith("  strategy_options:\n    fallback: random\n"),
        ContainsSubstring("learned_hybrid: unknown option 'fallback'"));
    CHECK_THROWS_WITH(
        launchWith("  strategy_options:\n    candidate_pool_size: many\n"),
        ContainsSubstring("option candidate_pool_size must be a positive integer"));
    alpaka::onHost::wait(queue);
}
