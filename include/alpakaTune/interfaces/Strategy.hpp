// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace alpakaTune
{

    /** A normalized point in the complete runtime, compile-time, and launch space.
     */
    using ParameterConfiguration = std::vector<float>;

    /** Lifecycle of the per-configuration timing record. */
    enum class ConfigurationState
    {
        unmeasured, ///< No current activation and no timed launch yet.
        warmingUp, ///< Current activation is consuming untimed warm-ups.
        measuring, ///< Current activation is retaining timed launches.
        retired, ///< Current fixed record or adaptive visit has ended.
    };

    /** Result of a rank comparison against the current statistically best record.
     */
    enum class RuntimeComparison
    {
        unavailable, ///< A directional comparison cannot yet be formed.
        faster, ///< Statistically faster than the current best comparator.
        slower, ///< Statistically slower than the current best comparator.
        inconclusive, ///< Available samples do not establish a direction.
    };

    /**
     * A stable view of one configuration's timing record.
     *
     * `seconds` is the robust estimate used by the tuner. `sampleCount` always
     * counts all measured samples, while `acceptedSampleCount` excludes samples
     * rejected by the MAD outlier filter.
     */
    struct RuntimeObservation
    {
        /** Robust runtime estimate used for strategy and winner decisions. */
        double seconds{};
        /** Raw retained sample count. */
        std::size_t sampleCount{};
        /** Samples remaining after MAD-based decision filtering. */
        std::size_t acceptedSampleCount{};
        /** Current timing-record lifecycle state. */
        ConfigurationState state{ConfigurationState::unmeasured};
        /** Directional rank comparison with the current best measured record. */
        RuntimeComparison comparisonToBest{RuntimeComparison::unavailable};
        /** Whether the configured relative confidence width was reached. */
        bool confidenceReached{};

        /** @brief Whether this fixed record or adaptive activation has ended. */
        [[nodiscard]] constexpr auto isFinished() const noexcept -> bool
        {
            return state == ConfigurationState::retired;
        }
    };

    /** @brief Normalized-parameter proposal algorithms. */
    enum class StrategyKind
    {
        exhaustive, ///< Deterministic Cartesian traversal.
        random, ///< Seeded uniform proposals.
        simulatedAnnealing, ///< Seeded local proposals with cooling acceptance.
        bayesianOptimization, ///< Bounded RBF lower-confidence-bound search.
        custom, ///< Application-defined algorithm, see registerStrategy() and TunerConfig::useStrategy().
    };

    /** @brief Return the stable YAML spelling of a strategy kind. */
    [[nodiscard]] constexpr auto strategyName(StrategyKind strategy) -> std::string_view
    {
        switch(strategy)
        {
        case StrategyKind::exhaustive:
            return "exhaustive";
        case StrategyKind::random:
            return "random";
        case StrategyKind::simulatedAnnealing:
            return "simulated_annealing";
        case StrategyKind::bayesianOptimization:
            return "bayesian_optimization";
        case StrategyKind::custom:
            return "custom";
        }
        return "unknown";
    }

    /** @brief Parse the YAML spelling of a built-in strategy.
     *
     * The YAML loader additionally accepts every name given to registerStrategy().
     * @throws std::runtime_error if @p name is not a built-in strategy.
     */
    [[nodiscard]] inline auto strategyFromName(std::string_view name) -> StrategyKind
    {
        if(name == "exhaustive")
            return StrategyKind::exhaustive;
        if(name == "random")
            return StrategyKind::random;
        if(name == "simulated_annealing")
            return StrategyKind::simulatedAnnealing;
        if(name == "bayesian_optimization")
            return StrategyKind::bayesianOptimization;
        throw std::runtime_error{
            "YAML tuning.strategy '" + std::string{name}
            + "' is not exhaustive, random, simulated_annealing or bayesian_optimization, and no "
              "strategy of that name was registered with alpakaTune::registerStrategy()."};
    }

    /** @brief Semantic category of one tuning dimension. */
    enum class TuningDimensionKind
    {
        runtime, ///< Values passed to the kernel at run time (RVals, intervals).
        compileTime, ///< Values or types selected among compiled variants (CVals, CTypes).
        launch, ///< Launch shape: frame count and extent, or blocks and threads.
        categorical, ///< Choices without a meaningful numeric order.
    };

    /** @brief Return a stable lower-case name of a dimension kind. */
    [[nodiscard]] constexpr auto tuningDimensionKindName(TuningDimensionKind kind) -> std::string_view
    {
        switch(kind)
        {
        case TuningDimensionKind::runtime:
            return "runtime";
        case TuningDimensionKind::compileTime:
            return "compile_time";
        case TuningDimensionKind::launch:
            return "launch";
        case TuningDimensionKind::categorical:
            return "categorical";
        }
        return "unknown";
    }

    /** @brief One normalized parameter of a tuning problem.
     *
     * A vector-valued tunable contributes one dimension per component; all of
     * them carry the tunable's name and differ in componentIndex.
     */
    struct TuningDimension
    {
        /** Name of the tunable this dimension belongs to. */
        std::string name;
        TuningDimensionKind kind{TuningDimensionKind::runtime};
        /** Number of discrete choices; the normalized step is 1 / (cardinality - 1). */
        std::size_t cardinality{};
        /** Component of a vector-valued tunable, zero for scalars. */
        std::size_t componentIndex{};
        /** Number of components of the tunable. */
        std::size_t vectorArity{1u};
        /** Numeric value of every choice in index order.
         *
         * Empty when a choice is not numeric (types, listed vectors) or when the
         * dimension has more than maximumListedValues choices.
         */
        std::vector<float> concreteValues;

        static constexpr std::size_t maximumListedValues = 4096u;
    };

    /** @brief Hardware limits of the device a tuner launches on, as reported by alpaka. */
    struct TuningDevice
    {
        std::string name;
        std::size_t multiProcessorCount{};
        std::size_t warpSize{};
        std::size_t maxThreadsPerBlock{};
        std::size_t maxBlocksPerGrid{};
        std::size_t globalMemCapacityBytes{};
        std::size_t sharedMemPerBlockBytes{};
    };

    /** @brief What a tuner tells a strategy about its task when it constructs it.
     *
     * The description is fixed for the lifetime of the tuner. It identifies the
     * workload by types and names only; launch and argument values are not part of
     * it, because they may change between launches of one tuner.
     */
    struct TuningProblem
    {
        /** Kernel type name. */
        std::string kernel;
        /** Launch specification type: layout, dimension, index type and executor. */
        std::string launchSpecification;
        /** Context entries passed to makeTuner, such as the device and a label,
         * each spelled "type=value" and sorted. */
        std::vector<std::string> context;
        /** Hash that identifies kernel, launch specification, metric, context and
         * tunables, but not the device, strategy or seed. A strategy can use it to
         * recognise the same workload on another device. */
        std::string workloadId;
        TuningDevice device;
        /** One entry per normalized parameter, in ParameterConfiguration order. */
        std::vector<TuningDimension> dimensions;
        /** Candidates known at construction; a generated catalog grows afterwards. */
        std::size_t candidateCount{};
        /** Whether candidates come from a generated catalog instead of the Cartesian product. */
        bool candidateCatalog{};
    };

    /** @brief Validate a strategy's normalized output against the tuning shape.
     * @throws std::invalid_argument for wrong dimensionality or values outside
     * the inclusive normalized range [0, 1].
     */
    inline void validateParameterConfiguration(
        ParameterConfiguration const& configuration,
        std::span<std::size_t const> dimensions)
    {
        if(configuration.size() != dimensions.size())
            throw std::invalid_argument{"A strategy returned the wrong number of normalized parameters."};
        for(auto const value : configuration)
        {
            if(!std::isfinite(value) || value < 0.0f || value > 1.0f)
                throw std::invalid_argument{"Strategy parameters must be finite floats "
                                            "in the inclusive range [0, 1]."};
        }
    }

    /**
     * @brief Read-only view of the tuner state that a strategy may consult.
     *
     * A recommendation is a vector with one float in [0, 1] for every tuning
     * dimension. Tuner owns the conversion to concrete candidate values.
     *
     * Every candidate has a stable ID in [0, candidateCount()). In a Cartesian
     * space the ID is the row-major index of the candidate; in a generated
     * catalog it is the position at which the candidate was added.
     */
    class StrategyContext
    {
    public:
        virtual ~StrategyContext() = default;

        /** Number of discrete values represented by every normalized parameter. */
        [[nodiscard]] virtual auto parameterSizes() const noexcept -> std::span<std::size_t const> = 0;

        /** @brief Whether the candidate may still be selected at all.
         *
         * False once a restriction, an application invalidation or a missing
         * metric excluded it. Unlike candidateAvailable(), a valid candidate may
         * currently be queued or already be completely measured.
         */
        [[nodiscard]] virtual auto candidateValid(std::size_t id) const -> bool
        {
            return candidateAvailable(id);
        }

        /** @brief Whether the tuning-space restrictions permit the candidate.
         *
         * Evaluates the restrictions without launching, so a strategy can rank
         * only permitted candidates. A launch may still reject a permitted
         * candidate for its current launch values.
         */
        [[nodiscard]] virtual auto candidatePermitted(std::size_t id) const -> bool
        {
            return candidateValid(id);
        }

        /**
         * Stable runtime observation for a normalized configuration, if sampled.
         *
         * The observation reports whether the record is still warming up or being
         * measured. This keeps record state useful to strategies without giving
         * them ownership of tuner state or a mutable history.
         */
        [[nodiscard]] virtual auto runtimeFor(ParameterConfiguration const& configuration) const
            -> std::optional<RuntimeObservation>
            = 0;

        /** @brief Whether candidates come from a generated catalog.
         *
         * The tuner then asks ParameterStrategy::recommendCandidate() for an ID
         * instead of ParameterStrategy::recommend() for a normalized vector.
         */
        [[nodiscard]] virtual auto hasCandidateCatalog() const noexcept -> bool
        {
            return false;
        }

        /** Number of candidates that currently have an ID. */
        [[nodiscard]] virtual auto candidateCount() const noexcept -> std::size_t
        {
            return 0u;
        }

        /** Normalized parameters of the candidate with this ID. */
        [[nodiscard]] virtual auto candidateConfiguration(std::size_t) const -> ParameterConfiguration
        {
            return {};
        }

        /** @brief Whether proposing the candidate now would start a measurement.
         *
         * False for invalid candidates, for candidates that are already queued and,
         * with fixed selection, for candidates that are completely measured.
         */
        [[nodiscard]] virtual auto candidateAvailable(std::size_t) const -> bool
        {
            return false;
        }

        /** Runtime observation of the candidate with this ID, if sampled. */
        [[nodiscard]] virtual auto candidateObservation(std::size_t) const -> std::optional<RuntimeObservation>
        {
            return std::nullopt;
        }
    };

    /** @brief Tuner-owned result of applying legality and admission policy. */
    enum class RecommendationDisposition
    {
        scheduled, ///< Candidate was accepted for queued or direct launch.
        activeDuplicate, ///< Accepted: candidate was already queue-resident.
        restrictionRejected, ///< Candidate violated a tuning-space restriction.
        userInvalidated, ///< Candidate failed an application-side evaluation.
        metricUnavailable, ///< Candidate's application metric was not supplied.
        revisitRejected, ///< Adaptive revisit-probability gate rejected it.
        budgetRejected, ///< Expected benefit cannot repay measurement cost.
        scoreRejected, ///< Adaptive relative-runtime gate rejected it.
    };

    /** @brief Base interface for algorithms that propose normalized parameters.
     *
     * Strategies do not own mandatory constraints, optional horizon admission,
     * queue state, or application lifetime. The tuner reports each proposal's
     * disposition once. Both scheduled and activeDuplicate are accepted
     * recommendations.
     *
     * Derive from this class, then select the strategy in code with
     * TunerConfig::useStrategy() or register it with registerStrategy() to name
     * it in YAML. Only recommend() is mandatory. The tuner constructs one
     * strategy per tuner and calls it from the thread that enqueues.
     */
    class ParameterStrategy
    {
    public:
        virtual ~ParameterStrategy() = default;

        /** @brief Produce one normalized proposal without an internal retry loop. */
        [[nodiscard]] virtual auto recommend(StrategyContext const& context) -> ParameterConfiguration = 0;

        /** @brief Whether recommendCandidate() is implemented.
         *
         * Required for generated candidate catalogs, where a normalized vector
         * does not identify a candidate.
         */
        [[nodiscard]] virtual auto supportsCandidateCatalog() const noexcept -> bool
        {
            return false;
        }

        /** @brief Propose one candidate of a generated catalog by its stable ID.
         *
         * Return nullopt when no candidate is worth proposing at the moment.
         */
        [[nodiscard]] virtual auto recommendCandidate(StrategyContext const&) -> std::optional<std::size_t>
        {
            return std::nullopt;
        }

        /** @brief Observe the tuner-owned result of the preceding recommendation.
         *
         * Called exactly once for every vector returned by recommend(). Strategies
         * may use this to track only proposals accepted for execution.
         */
        virtual void recommendationResult(ParameterConfiguration const&, RecommendationDisposition)
        {
        }

        /** @brief Result of the preceding recommendCandidate(), with the exact ID.
         *
         * Forwards to recommendationResult() unless overridden.
         */
        virtual void candidateRecommendationResult(
            std::size_t,
            ParameterConfiguration const& configuration,
            RecommendationDisposition disposition)
        {
            recommendationResult(configuration, disposition);
        }

        /** @brief Remove an invalidated catalog candidate from strategy state.
         *
         * Forwards to configurationInvalidated() unless overridden.
         */
        virtual void candidateInvalidated(std::size_t, ParameterConfiguration const& configuration)
        {
            configurationInvalidated(configuration);
        }

        /** @brief Remove a post-evaluation-invalid candidate from strategy state. */
        virtual void configurationInvalidated(ParameterConfiguration const&)
        {
        }

        /** @brief Serialize what the strategy learned, to be stored with the history.
         *
         * The tuner stores the text unchanged next to the measurements and hands
         * it to restoreState() of a strategy with the same name in a later run.
         * Return an empty string to store nothing, which is the default.
         */
        [[nodiscard]] virtual auto saveState() const -> std::string
        {
            return {};
        }

        /** @brief Continue from a state that saveState() wrote in an earlier run.
         *
         * Called at most once, before the first recommendation. Return false to
         * reject a state that is malformed or belongs to another version of the
         * strategy; the tuner then proceeds as if none had been stored.
         */
        [[nodiscard]] virtual auto restoreState(std::string_view) -> bool
        {
            return false;
        }

        /** @brief Short diagnostic text reported as TunerInfo::strategyStatus.
         *
         * Empty by default. A strategy may report, for example, that it fell back
         * to another algorithm.
         */
        [[nodiscard]] virtual auto status() const -> std::string
        {
            return {};
        }
    };

    /** @brief Free-form settings of a custom strategy, for example a model path.
     *
     * They come from the YAML map `tuning.strategy_options` or from
     * TunerConfig::strategyOptions. The tuner does not interpret them.
     */
    using StrategyOptions = std::map<std::string, std::string, std::less<>>;

    /** @brief Everything a tuner hands to the factory of its strategy. */
    struct StrategySetup
    {
        /** Description of the tuning task. */
        TuningProblem problem;
        /** Seed derived from TunerConfig::randomSeed and the tuner identity. Using
         * only this seed for random decisions keeps a run reproducible. */
        std::uint64_t seed{};
        /** Settings of this strategy from the configuration. */
        StrategyOptions options;
    };

    /** @brief Constructs the strategy of one tuner.
     *
     * Called once per tuner, at its first launch.
     */
    using StrategyFactory = std::function<std::unique_ptr<ParameterStrategy>(StrategySetup const&)>;

    /** @brief An application-defined strategy and the name it is persisted under. */
    struct CustomStrategy
    {
        /** Identifies the strategy in histories; saved state is restored only under the same name. */
        std::string name;
        StrategyFactory make;
    };

    namespace detail
    {

        /** Names that a custom strategy must not take. */
        [[nodiscard]] inline auto isReservedStrategyName(std::string_view name) -> bool
        {
            for(auto builtIn :
                {StrategyKind::exhaustive,
                 StrategyKind::random,
                 StrategyKind::simulatedAnnealing,
                 StrategyKind::bayesianOptimization,
                 StrategyKind::custom})
                if(name == strategyName(builtIn))
                    return true;
            return false;
        }

        /** Process-wide strategies that YAML can select by name. */
        struct StrategyRegistry
        {
            std::mutex mutex;
            std::map<std::string, StrategyFactory, std::less<>> factories;
        };

        [[nodiscard]] inline auto strategyRegistry() -> StrategyRegistry&
        {
            static StrategyRegistry registry;
            return registry;
        }

        /** The factory registered under @p name, or an empty function. */
        [[nodiscard]] inline auto registeredStrategy(std::string_view name) -> StrategyFactory
        {
            auto& registry = strategyRegistry();
            auto const lock = std::lock_guard{registry.mutex};
            auto const found = registry.factories.find(name);
            return found == registry.factories.end() ? StrategyFactory{} : found->second;
        }

    } // namespace detail

    /** @brief Make a custom strategy selectable as `tuning.strategy: <name>` in YAML.
     *
     * Register before the configuration is loaded, that is before the first
     * makeTuner() or tunerConfig() call that reads the YAML file naming the
     * strategy. Registering a name again replaces its factory. A strategy that
     * is only selected in code needs no registration; see
     * TunerConfig::useStrategy().
     *
     * @param name identifies the strategy in YAML and in persistent histories.
     * @param make constructs the strategy of each tuner that selects it.
     * @throws std::invalid_argument for an empty or built-in name or an empty
     * factory.
     */
    inline void registerStrategy(std::string name, StrategyFactory make)
    {
        if(name.empty())
            throw std::invalid_argument{"A custom strategy needs a non-empty name."};
        if(detail::isReservedStrategyName(name))
            throw std::invalid_argument{"A custom strategy must not use the reserved name '" + name + "'."};
        if(!make)
            throw std::invalid_argument{"Strategy '" + name + "' needs a factory."};
        auto& registry = detail::strategyRegistry();
        auto const lock = std::lock_guard{registry.mutex};
        registry.factories.insert_or_assign(std::move(name), std::move(make));
    }

    /** @brief Names of the registered strategies in alphabetical order. */
    [[nodiscard]] inline auto registeredStrategyNames() -> std::vector<std::string>
    {
        auto& registry = detail::strategyRegistry();
        auto const lock = std::lock_guard{registry.mutex};
        auto names = std::vector<std::string>{};
        for(auto const& entry : registry.factories)
            names.push_back(entry.first);
        return names;
    }

} // namespace alpakaTune
