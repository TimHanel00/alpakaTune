// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0

#include <alpaka/alpaka.hpp>

#include <alpakaTune/alpakaTune.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using Catch::Matchers::ContainsSubstring;
    using Vec = alpaka::Vec<std::size_t, 1u>;

    inline constexpr auto level = ALPAKA_TUNE_TUNABLE("level");
    inline constexpr auto outer = ALPAKA_TUNE_TUNABLE("outer");
    inline constexpr auto inner = ALPAKA_TUNE_TUNABLE("inner");

    struct Kernel
    {
        ALPAKA_FN_ACC void operator()(auto const&, auto const&...) const
        {
        }
    };

    /** What the tuner told the strategy, recorded for the test to inspect. */
    struct Log
    {
        std::size_t constructed{};
        std::optional<alpakaTune::TuningProblem> problem;
        std::uint64_t seed{};
        alpakaTune::StrategyOptions options;
        std::vector<std::string> saved;
        std::vector<std::string> offered;
        std::vector<bool> permitted;
    };

    /** Proposes the candidates from the last to the first and counts the scheduled ones. */
    class Descending final : public alpakaTune::ParameterStrategy
    {
    public:
        Descending(std::shared_ptr<Log> log, bool acceptState) : m_log(std::move(log)), m_acceptState(acceptState)
        {
        }

        [[nodiscard]] auto recommend(alpakaTune::StrategyContext const& context)
            -> alpakaTune::ParameterConfiguration override
        {
            auto const count = context.candidateCount();
            if(m_log->permitted.empty())
                for(std::size_t id = 0u; id < count; ++id)
                    m_log->permitted.push_back(context.candidatePermitted(id));
            return context.candidateConfiguration(count - 1u - m_next++ % count);
        }

        void recommendationResult(
            alpakaTune::ParameterConfiguration const&,
            alpakaTune::RecommendationDisposition disposition) override
        {
            if(disposition == alpakaTune::RecommendationDisposition::scheduled)
                ++m_scheduled;
        }

        [[nodiscard]] auto saveState() const -> std::string override
        {
            m_log->saved.push_back("scheduled=" + std::to_string(m_scheduled));
            return m_log->saved.back();
        }

        [[nodiscard]] auto restoreState(std::string_view state) -> bool override
        {
            m_log->offered.emplace_back(state);
            constexpr auto prefix = std::string_view{"scheduled="};
            if(!m_acceptState || !state.starts_with(prefix))
                return false;
            state.remove_prefix(prefix.size());
            return std::from_chars(state.data(), state.data() + state.size(), m_scheduled).ec == std::errc{};
        }

        [[nodiscard]] auto status() const -> std::string override
        {
            return "descending";
        }

        [[nodiscard]] auto scheduled() const noexcept -> std::size_t
        {
            return m_scheduled;
        }

    private:
        std::shared_ptr<Log> m_log;
        bool m_acceptState;
        std::size_t m_next{};
        std::size_t m_scheduled{};
    };

    auto hostDevice()
    {
        return alpaka::onHost::makeDeviceSelector(
                   alpaka::onHost::DeviceSpec{alpaka::api::host, alpaka::deviceKind::cpu})
            .makeDevice(0u);
    }

    /** Online exploration with fixed selection: every candidate is measured once. */
    auto baseConfig()
    {
        auto config = alpakaTune::TunerConfig{};
        config.exploration = alpakaTune::ExplorationPolicy::online;
        config.selection = alpakaTune::SelectionPolicy::fixed;
        config.runsPerCandidate = config.minimumRunsPerCandidate = 1u;
        config.mannWhitneyEarlyStop = false;
        config.maximumExecutions = 1000u;
        config.maximumRetiredConfigurations.reset();
        config.queue.reset();
        config.history = {.read = false, .write = false};
        config.completeHistory = {.read = false, .write = false};
        return config;
    }

    auto descendingConfig(std::shared_ptr<Log> log, bool acceptState = true, std::string name = "descending")
    {
        auto config = baseConfig();
        config.useStrategy(
            std::move(name),
            [log = std::move(log), acceptState](alpakaTune::StrategySetup const& setup)
            {
                ++log->constructed;
                log->problem = setup.problem;
                log->seed = setup.seed;
                log->options = setup.options;
                return std::make_unique<Descending>(log, acceptState);
            });
        return config;
    }

    /** Launch once and supply the candidate index as the cost, so that candidate 0 wins. */
    void launch(auto& tuner, auto& queue, auto const& bundle)
    {
        auto const frame = alpaka::onHost::FrameSpec{Vec{1u}, Vec{1u}, alpaka::exec::cpuSerial};
        tuner.enqueue(queue, frame, bundle);
        tuner.provideMetric(1.0 + static_cast<double>(tuner.lastConfig().candidateIndex));
    }
} // namespace

TEST_CASE("a custom strategy is constructed from the tuning problem and drives the search", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto log = std::make_shared<Log>();
    auto tuner = alpakaTune::makeTuner(
        descendingConfig(log),
        alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
        device,
        alpakaTune::customMetric("cost"),
        "custom-strategy");
    auto const bundle = alpaka::KernelBundle{Kernel{}, level};

    CHECK(tuner.strategyKind() == alpakaTune::StrategyKind::custom);
    // The strategy is constructed with the first launch, when the launch types are known.
    CHECK(tuner.strategy() == nullptr);
    CHECK(log->constructed == 0u);

    launch(tuner, queue, bundle);
    CHECK(log->constructed == 1u);
    CHECK(tuner.lastConfig().candidateIndex == 2u);
    REQUIRE(tuner.strategy() != nullptr);
    CHECK(dynamic_cast<Descending const*>(tuner.strategy()) != nullptr);
    CHECK(tuner.info().strategyStatus == std::optional<std::string>{"descending"});

    REQUIRE(log->problem);
    auto const& problem = *log->problem;
    CHECK_FALSE(problem.kernel.empty());
    CHECK_FALSE(problem.launchSpecification.empty());
    CHECK_FALSE(problem.workloadId.empty());
    CHECK_FALSE(problem.device.name.empty());
    // Every context entry is spelled "type=value"; the label given to makeTuner is one of them.
    CHECK(
        std::ranges::any_of(
            problem.context,
            [](std::string const& entry) { return entry.ends_with("=custom-strategy"); }));
    CHECK(problem.candidateCount == 3u);
    CHECK_FALSE(problem.candidateCatalog);
    REQUIRE(problem.dimensions.size() == 1u);
    CHECK(problem.dimensions[0].name == "level");
    CHECK(problem.dimensions[0].kind == alpakaTune::TuningDimensionKind::runtime);
    CHECK(problem.dimensions[0].cardinality == 3u);
    CHECK(problem.dimensions[0].vectorArity == 1u);
    CHECK(problem.dimensions[0].concreteValues == std::vector{2.0f, 4.0f, 8.0f});

    launch(tuner, queue, bundle);
    CHECK(tuner.lastConfig().candidateIndex == 1u);
    launch(tuner, queue, bundle);
    CHECK(tuner.lastConfig().candidateIndex == 0u);
    // Completion is noticed at the latest by the launch after the last measurement.
    if(!tuner.completed())
        launch(tuner, queue, bundle);
    REQUIRE(tuner.completed());
    CHECK(tuner.bestCandidateIndex() == 0u);
    CHECK(dynamic_cast<Descending const&>(*tuner.strategy()).scheduled() == 3u);
    alpaka::onHost::wait(queue);
}

TEST_CASE("a built-in strategy reports no status", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto tuner = alpakaTune::makeTuner(
        baseConfig(),
        alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
        device,
        alpakaTune::customMetric("cost"));
    launch(tuner, queue, alpaka::KernelBundle{Kernel{}, level});
    CHECK(tuner.strategy() != nullptr);
    CHECK_FALSE(tuner.info().strategyStatus.has_value());
    alpaka::onHost::wait(queue);
}

TEST_CASE("the strategy seed follows the configured seed and the tuner identity", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const bundle = alpaka::KernelBundle{Kernel{}, level};
    auto seedOf = [&](std::uint64_t randomSeed, char const* label)
    {
        auto log = std::make_shared<Log>();
        auto config = descendingConfig(log);
        config.randomSeed = randomSeed;
        auto tuner = alpakaTune::makeTuner(
            config,
            alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
            device,
            alpakaTune::customMetric("cost"),
            label);
        launch(tuner, queue, bundle);
        return log->seed;
    };
    CHECK(seedOf(7u, "first") == seedOf(7u, "first"));
    CHECK(seedOf(7u, "first") != seedOf(8u, "first"));
    CHECK(seedOf(7u, "first") != seedOf(7u, "second"));
    alpaka::onHost::wait(queue);
}

TEST_CASE("a strategy can ask which candidates the restrictions permit", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto log = std::make_shared<Log>();
    auto tuner = alpakaTune::makeTuner(
        descendingConfig(log),
        alpakaTune::constrain(
            alpakaTune::TunableBundle{outer(alpakaTune::RVals{0, 1}), inner(alpakaTune::RVals<int>(0, 4))},
            alpakaTune::restrict(inner, [](int value) { return value < 2; })),
        device,
        alpakaTune::customMetric("cost"));
    launch(tuner, queue, alpaka::KernelBundle{Kernel{}, outer, inner});

    // Row-major order: outer is the slower index, inner runs over 0..4.
    CHECK(log->permitted == std::vector{true, true, false, false, false, true, true, false, false, false});
    REQUIRE(log->problem);
    CHECK(log->problem->dimensions.size() == 2u);
    alpaka::onHost::wait(queue);
}

TEST_CASE("an unusable custom strategy is reported at the first launch", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const frame = alpaka::onHost::FrameSpec{Vec{1u}, Vec{1u}, alpaka::exec::cpuSerial};

    SECTION("the factory returns no strategy")
    {
        auto config = baseConfig();
        config.useStrategy(
            "absent",
            [](alpakaTune::StrategySetup const&) { return std::unique_ptr<alpakaTune::ParameterStrategy>{}; });
        auto tuner = alpakaTune::makeTuner(
            config,
            alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
            device,
            alpakaTune::customMetric("cost"));
        CHECK_THROWS_WITH(
            tuner.enqueue(queue, frame, alpaka::KernelBundle{Kernel{}, level}),
            ContainsSubstring("The factory of strategy 'absent' returned no strategy"));
    }

    SECTION("the strategy cannot search a generated catalog")
    {
        auto log = std::make_shared<Log>();
        auto tuner = alpakaTune::makeTuner(
            descendingConfig(log),
            alpakaTune::TunableBundle{level(alpakaTune::autoCandidates(alpakaTune::interval(1, 1'000'000'000)))},
            device,
            alpakaTune::customMetric("cost"));
        CHECK_THROWS_WITH(
            tuner.enqueue(queue, frame, alpaka::KernelBundle{Kernel{}, level}),
            ContainsSubstring("Strategy 'descending' cannot search a generated candidate catalog"));
        REQUIRE(log->problem);
        CHECK(log->problem->candidateCatalog);
    }
    alpaka::onHost::wait(queue);
}

TEST_CASE("a registered strategy is selected by name in YAML and receives its options", "[custom-strategy]")
{
    auto log = std::make_shared<Log>();
    alpakaTune::registerStrategy(
        "descending_registered",
        [log](alpakaTune::StrategySetup const& setup)
        {
            ++log->constructed;
            log->options = setup.options;
            return std::make_unique<Descending>(log, true);
        });
    auto const names = alpakaTune::registeredStrategyNames();
    CHECK(std::ranges::find(names, std::string{"descending_registered"}) != names.end());

    auto const path = std::filesystem::temp_directory_path() / "alpakaTune-custom-strategy-test.yaml";
    auto load = [&](std::string const& strategyLines)
    {
        {
            auto output = std::ofstream{path};
            output << "schema_version: 4\ntuning:\n  selection: fixed\n  runs_per_candidate: 1\n"
                      "  maximum_executions: 1000\n"
                   << strategyLines;
        }
        return alpakaTune::TunerConfig::fromYaml(path);
    };

    auto const config
        = load("  strategy: descending_registered\n  strategy_options:\n    model: weights.bin\n    depth: 3\n");
    CHECK(config.strategy == alpakaTune::StrategyKind::custom);
    CHECK(config.selectedStrategyName() == "descending_registered");
    auto const expected = alpakaTune::StrategyOptions{{"depth", "3"}, {"model", "weights.bin"}};
    CHECK(config.strategyOptions == expected);

    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto tuner = alpakaTune::makeTuner(
        config,
        alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
        device,
        alpakaTune::customMetric("cost"));
    launch(tuner, queue, alpaka::KernelBundle{Kernel{}, level});
    CHECK(log->constructed == 1u);
    CHECK(log->options == expected);
    CHECK(tuner.lastConfig().candidateIndex == 2u);
    alpaka::onHost::wait(queue);

    CHECK_THROWS_WITH(
        load("  strategy: never_registered\n"),
        ContainsSubstring("YAML tuning.strategy 'never_registered' is not")
            && ContainsSubstring("no strategy of that name was registered"));
    CHECK_THROWS_WITH(
        load("  strategy: descending_registered\n  strategy_options:\n    model: [1, 2]\n"),
        ContainsSubstring("YAML tuning.strategy_options.model must be a single value"));
    std::filesystem::remove(path);
}

TEST_CASE("options given in code reach the strategy", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto log = std::make_shared<Log>();
    auto config = descendingConfig(log);
    config.strategyOptions = {{"start", "first"}};
    auto tuner = alpakaTune::makeTuner(
        config,
        alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
        device,
        alpakaTune::customMetric("cost"));
    launch(tuner, queue, alpaka::KernelBundle{Kernel{}, level});
    CHECK(log->options == alpakaTune::StrategyOptions{{"start", "first"}});
    alpaka::onHost::wait(queue);
}

TEST_CASE("a strategy cannot be registered under an unusable name", "[custom-strategy]")
{
    auto const make
        = [](alpakaTune::StrategySetup const&) { return std::unique_ptr<alpakaTune::ParameterStrategy>{}; };
    CHECK_THROWS_WITH(alpakaTune::registerStrategy("", make), ContainsSubstring("non-empty name"));
    CHECK_THROWS_WITH(alpakaTune::registerStrategy("random", make), ContainsSubstring("reserved name 'random'"));
    CHECK_THROWS_WITH(alpakaTune::registerStrategy("custom", make), ContainsSubstring("reserved name 'custom'"));
    CHECK_THROWS_WITH(
        alpakaTune::registerStrategy("unusable", alpakaTune::StrategyFactory{}),
        ContainsSubstring("Strategy 'unusable' needs a factory"));
    auto const names = alpakaTune::registeredStrategyNames();
    CHECK(std::ranges::find(names, std::string{"unusable"}) == names.end());
}

#if ALPAKA_TUNE_HAS_JSON
TEST_CASE("strategy state is saved with the history and restored under the same name", "[custom-strategy]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const bundle = alpaka::KernelBundle{Kernel{}, level};
    auto const directory = std::filesystem::temp_directory_path() / "alpakaTune-custom-strategy-test";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);

    auto run = [&](std::shared_ptr<Log> log, bool acceptState, std::string name, std::size_t launches)
    {
        auto config = descendingConfig(std::move(log), acceptState, std::move(name));
        config.history = {.file = directory / "compact.json", .read = true, .write = true};
        config.completeHistory = {.file = directory / "complete.json", .read = true, .write = true};
        auto tuner = alpakaTune::makeTuner(
            config,
            alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
            device,
            alpakaTune::customMetric("cost"),
            "custom-strategy-state");
        for(std::size_t index = 0u; index < launches && !tuner.completed(); ++index)
            launch(tuner, queue, bundle);
        alpaka::onHost::wait(queue);
    };

    // The first run measures all three candidates and completes.
    auto first = std::make_shared<Log>();
    run(first, true, "descending", 10u);
    alpakaTune::flushPersistence();
    CHECK(first->offered.empty());
    REQUIRE_FALSE(first->saved.empty());
    CHECK(first->saved.back() == "scheduled=3");

    // The state of the finished run is handed to the next strategy of that name.
    auto second = std::make_shared<Log>();
    run(second, true, "descending", 1u);
    CHECK(second->offered == std::vector<std::string>{"scheduled=3"});

    // A strategy that rejects the compact state is offered the complete history's copy.
    auto rejecting = std::make_shared<Log>();
    run(rejecting, false, "descending", 1u);
    REQUIRE(rejecting->offered.size() == 2u);
    CHECK(rejecting->offered[0].starts_with("scheduled="));
    CHECK(rejecting->offered[1].starts_with("scheduled="));

    // State is private to the strategy that wrote it.
    auto other = std::make_shared<Log>();
    run(other, true, "another", 1u);
    CHECK(other->offered.empty());

    alpakaTune::flushPersistence();
    std::filesystem::remove_all(directory);
}
#endif

TEST_CASE("the launch record is bounded and launches stay countable", "[execution-history]")
{
    auto device = hostDevice();
    auto queue = alpakaTune::makeQueue(device, alpaka::queueKind::nonBlocking, alpakaTune::timing::disabled);
    auto const bundle = alpaka::KernelBundle{Kernel{}, level};
    auto tunerWithLimit = [&](std::optional<std::size_t> limit)
    {
        auto config = baseConfig();
        config.executionHistoryLimit = limit;
        return alpakaTune::makeTuner(
            config,
            alpakaTune::TunableBundle{level(alpakaTune::RVals{2, 4, 8})},
            device,
            alpakaTune::customMetric("cost"));
    };

    SECTION("at least the configured number of recent launches is retained")
    {
        auto tuner = tunerWithLimit(4u);
        for(std::size_t index = 0u; index < 20u; ++index)
        {
            launch(tuner, queue, bundle);
            CHECK(tuner.launchCount() == index + 1u);
            CHECK(tuner.lastConfig().executionIndex == index);
            CHECK(tuner.lastConfig().metricValue.has_value());
            CHECK(tuner.history().size() >= std::min<std::size_t>(index + 1u, 4u));
            CHECK(tuner.history().size() <= 8u);
        }
        auto const history = tuner.history();
        REQUIRE(history.size() == 8u);
        // The retained records are the most recent launches in launch order.
        for(std::size_t position = 0u; position < history.size(); ++position)
            CHECK(history[position].executionIndex == 12u + position);
    }

    SECTION("a limit of one keeps the launch that awaits its metric")
    {
        auto tuner = tunerWithLimit(1u);
        for(std::size_t index = 0u; index < 6u; ++index)
            launch(tuner, queue, bundle);
        CHECK(tuner.launchCount() == 6u);
        CHECK(tuner.history().size() <= 2u);
        CHECK(tuner.lastConfig().executionIndex == 5u);
        CHECK(tuner.lastConfig().metricValue.has_value());
    }

    SECTION("without a limit every launch is retained")
    {
        auto tuner = tunerWithLimit(std::nullopt);
        for(std::size_t index = 0u; index < 20u; ++index)
            launch(tuner, queue, bundle);
        CHECK(tuner.history().size() == 20u);
        CHECK(tuner.launchCount() == 20u);
    }
    alpaka::onHost::wait(queue);
}
