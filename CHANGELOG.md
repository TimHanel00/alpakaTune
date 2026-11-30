# Changelog
All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

First release of alpakaTune, a header-only C++20 library for tuning launch shapes and kernel parameters of
[alpaka](https://github.com/alpaka-group/alpaka) kernels. It builds on alpaka 3.0.0.

### Added

- Tuners created with `makeTuner` that select a configuration on every `enqueue` and learn from measured launches.
- Runtime (`RVals`), compile-time (`CVals`, `CTypes`) and automatically generated candidates, including launch
  shapes derived from a `FrameSpec`.
- Exhaustive, random, simulated-annealing and Bayesian-optimization search strategies.
- Application-defined strategies: derive from `ParameterStrategy`, then select the strategy in code with
  `TunerConfig::useStrategy` or register it with `registerStrategy` to name it in YAML. A strategy receives a
  description of the tuning problem and its own `strategy_options`, can save state with the history and reports a
  status through `TunerInfo`.
- The learned-hybrid strategy as an add-on of the custom-strategy interface: a frozen offline-trained model ranks
  candidates and a small adapter learns from the measurements of the current run. Select it with
  `tuning.strategy: learned_hybrid` and pass the model in `strategy_options`.
- Independent exploration (online, offline) and selection (adaptive, fixed) policies, configured in YAML or in code.
- Persistent JSON histories for replaying or adapting saved measurements in later runs.
- Application-defined metrics, and optional counter-based metrics through alpakaMetrics (experimental).
- A bounded record of recent launches (`Tuner::history`, `TunerConfig::executionHistoryLimit`) and a launch counter
  (`Tuner::launchCount`).
- Version macros in `alpakaTune/version.hpp`.
- Examples, a benchmark runner and visualizer, and a user guide.
