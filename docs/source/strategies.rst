Strategies
==========

Start with ``exhaustive`` for a small space so every candidate can be tested.
For larger spaces, ``random`` is a simple sampling baseline;
``simulated_annealing`` and ``bayesian_optimization`` use prior observations to
propose new points. When none of them fits, write your own; see
:ref:`custom-strategies`. No strategy can compensate for an invalid candidate
space.

Change ``config.strategy`` in C++, or the ``tuning.strategy`` field in your
complete YAML file. The snippet below is only a configuration fragment.

Strategies run only during online exploration. Offline adaptive selection and
adaptation after exploration completes reuse measured configurations directly,
without asking a strategy to search again.

Constraints, the horizon gate, the optional queue, the exploration/selection
policies, and the strategy have separate responsibilities. A ``ParameterStrategy`` recommends a
configuration. The tuner always applies constraints, then applies adaptive
horizon rejection when configured. A configured ``CandidateQueue`` next
interleaves accepted candidates and limits consecutive runs; without it, the
accepted recommendation launches directly. The selected
:doc:`execution_modes` policies own measurement lifetime, revisits, and
production launches.

Strategy interface
------------------

For an explicit Cartesian space, a parameter configuration is
``std::vector<float>`` with one normalized value
in ``[0, 1]`` per tuning dimension. A strategy receives a read-only
``StrategyContext`` with these basic operations:

* ``parameterSizes()`` gives the number of discrete values in each dimension;
* ``runtimeFor(configuration)`` returns a read-only ``RuntimeObservation``, if
  that normalized configuration has already been sampled.

The strategy object owns all other state. It does not access the alpaka queue,
kernel, device, cache, or tuning internals. ``Tuner`` validates the returned
vector, maps it once to the nearest discrete Cartesian candidate, applies
mandatory constraints and the optional horizon gates, and then either queues
or directly launches it. The tuner reports that disposition to the strategy.
A repeated or rejected point is not silently changed into another
configuration.

The observation exposes the robust runtime estimate, raw and accepted sample
counts, record state, confidence status, and the result of a rank comparison to
the current best record. ``isFinished()`` lets a strategy wait for a stable
result instead of treating a partial configuration as final.

Every candidate also has a stable ID. The context exposes
``candidateCount()``, ``candidateConfiguration(id)``,
``candidateObservation(id)`` and three predicates:

* ``candidateAvailable(id)``: proposing the candidate now would start a
  measurement;
* ``candidateValid(id)``: the candidate has not been excluded by a
  restriction, an application invalidation or a missing metric;
* ``candidatePermitted(id)``: the candidate is valid and the tuning-space
  restrictions accept it. This evaluates the restrictions without launching,
  so a strategy can rank only permitted candidates.

In an explicit Cartesian space the ID is the row-major index and a strategy
may use either IDs or normalized vectors. Automatic spaces identify candidates
by ID only (``hasCandidateCatalog()`` is true): a strategy must opt in through
``supportsCandidateCatalog()`` and implement ``recommendCandidate()`` to
return a registered ID. It can handle exact-ID feedback through
``candidateRecommendationResult()`` and ``candidateInvalidated()``. See
:doc:`automatic_spaces` for catalog generation.

Timing records and comparisons
------------------------------

Each timing record retains raw samples, tracks raw min/max/mean, and computes
a robust median and mean after MAD-based outlier rejection. The robust median is the
runtime used to select the winner and reported to strategies, so isolated host
scheduling spikes do not distort tuning decisions.

In ``online/fixed``, a non-parametric median confidence interval is checked
every ``ci_check_interval`` samples (99% confidence by default). A record
completes once the interval is within ``ci_relative_width`` and
``minimum_runs_per_candidate`` has been met,
or at ``runs_per_candidate``. If ``mann_whitney_early_stop`` is enabled, the
tuner also compares a non-incumbent record with the current best record after
``mann_whitney_min_samples`` accepted samples each (eight by default). A
statistically slower record is retired early with a directional, one-sided
Mann-Whitney U test at ``mann_whitney_alpha`` (5% by default). The test uses
exact probabilities for small non-tied histories and a continuity- and
tie-corrected normal approximation afterward.

This rank-based retirement is performed before a strategy receives the final
observation, so random, annealing, and Bayesian strategies all operate on the
same statistically filtered history without mutable access to it.

``online/adaptive`` instead ends a candidate residency after its configured
activation burst and maintains a rolling fixed-size sample window. It does not
apply confidence, maximum-sample, or rank-test retirement inside that burst.
Adaptive reuse under either exploration policy updates the same rolling window,
without residency bursts or retirement checks.

Built-in strategies
-------------------

``exhaustive`` enumerates every discrete configuration. ``random`` proposes
uniform normalized points. ``simulated_annealing`` owns an accepted state and
perturbs it with a cooling radius. ``bayesian_optimization`` owns its requested
points and queries their runtimes to fit a bounded RBF surrogate, selecting a
lower-confidence-bound proposal. For automatic spaces, built-in strategies
select registered candidate IDs and incorporate newly generated catalog entries;
``exhaustive`` covers the current catalog, which may trigger further generation.

``learned_hybrid`` loads a compact offline-trained candidate ranker and scores
a bounded, deterministically sampled candidate pool in batches. It reserves
part of its recommendations for diverse or uncertain points. The shared model
remains frozen while a small residual adapter learns from retired measurements
in the current context and re-sorts only the active pool. The adapter is saved
with the history and restored only for the exact same model file.

The strategy is an add-on built on the interface described under
:ref:`custom-strategies`; including ``<alpakaTune/alpakaTune.hpp>`` registers
it. It reads these ``strategy_options``:

.. code-block:: yaml

   tuning:
     strategy: learned_hybrid
     strategy_options:
       model: /path/to/model.atml
       candidate_pool_size: 4096
       candidate_batch_size: 256

Without ``model`` the model bundled with your installation is used. When no
model can be loaded, or it does not fit the tuning problem, the strategy
proposes random candidates and says so in ``TunerInfo::strategyStatus``, for
example ``fallback_artifact_unavailable``; with a working model the status is
``active``. To train a model, use the separate `alpakaTune-ml
<https://github.com/TimHanel00/alpakaTune-ml>`_ repository. Automatic spaces
require a model with feature schema 2; schema 1 serves manual spaces.

Select one in YAML:

.. code-block:: yaml

   tuning:
     strategy: bayesian_optimization
     random_seed: 17

A numeric seed is a deterministic base seed. The tuner mixes it with the
stable tuning-context fingerprint, so the same context is reproducible while
different kernels and identity entries do not receive identical random
candidate streams. Use ``random_seed: nondeterministic`` only when a
fresh, non-reproducible stream is explicitly desired. Seeded strategies are
reproducible for one C++ standard library; the standard does not fix the
sequences of its random distributions.

.. _custom-strategies:

Custom strategies
-----------------

A custom strategy derives from ``alpakaTune::ParameterStrategy`` and implements
``recommend(StrategyContext const&)``; every other member is optional. There
are two ways to select it:

* ``alpakaTune::registerStrategy(name, factory)`` makes it selectable by name
  in YAML, exactly like a built-in strategy. Register before the YAML file is
  loaded, that is before the first ``makeTuner`` or ``tunerConfig`` call that
  reads it.
* ``TunerConfig::useStrategy(name, factory, options)`` selects it in code and
  needs no registration.

.. literalinclude:: ../examples/custom_strategy/main.cpp
   :language: cpp
   :start-after: [select-begin]
   :end-before: [select-end]
   :dedent: 4

A YAML file names the registered strategy and passes it settings:

.. literalinclude:: ../examples/custom_strategy/hill_climb.yaml
   :language: yaml

``strategy_options`` is a map of single values that the tuner hands to the
factory unchanged, as text; a model path or a search depth belongs here.
Built-in strategies take no options, so the map is an error with one of them.
The options are also recorded in the complete history.

The tuner calls the factory once per tuner, at its first launch, when the
launch types are known. The ``StrategySetup`` it receives contains:

* ``problem``, a ``TuningProblem`` that describes the task: kernel and
  launch-specification type names, the context entries given to ``makeTuner``,
  a ``workloadId`` that is independent of the device, the device's hardware
  limits as reported by alpaka, and one ``TuningDimension`` per normalized
  parameter with its name, kind (runtime, compile-time, launch or
  categorical), number of choices and, where the choices are numeric, their
  values;
* ``seed``, the seed described above. A strategy that draws all random
  decisions from it keeps the run reproducible;
* ``options``, the settings from ``strategy_options``.

The complete strategy of this example measures the neighbours of the best
configuration it has found:

.. literalinclude:: ../examples/custom_strategy/main.cpp
   :language: cpp
   :start-after: [strategy-begin]
   :end-before: [strategy-end]

The optional members connect a strategy to the rest of the tuner:

* ``recommendationResult()`` reports what the tuner did with each proposal.
  The tuner neither repairs a rejected proposal nor asks the strategy to
  retry internally; it calls ``recommend()`` again. After
  ``maximum_consecutive_strategy_retries`` rejections in a row, fixed
  selection ends exploration and adaptive selection measures the best known
  configuration instead.
* ``saveState()`` returns text that the tuner stores unchanged in both history
  files, next to the measurements. A later tuner hands it to
  ``restoreState()`` of the strategy with the same name. Returning ``false``
  rejects a state, for example one written by an older version; the tuner then
  offers the copy of the other history file, if there is one. Include your own
  version marker and whatever identifies the data the state depends on.
* ``status()`` returns a short diagnostic text that appears as
  ``TunerInfo::strategyStatus``. ``Tuner::strategy()`` returns the object
  itself for richer diagnostics through ``dynamic_cast``.

A strategy is called only from the thread that enqueues on its tuner. The
example is built and run by the test suite; its sources are in
``docs/examples/custom_strategy``.
