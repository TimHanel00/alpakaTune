API reference
=============

This page lists the public types and functions of alpakaTune. It is generated
from the documentation comments in the headers. Include
``<alpakaTune/alpakaTune.hpp>``; all names are in the namespace ``alpakaTune``.
The guides explain how the parts work together; start with
:doc:`getting_started`.

Creating a tuner
----------------

``makeTuner`` creates a tuner from a ``TunableBundle`` and optional context
arguments. Pass a ``TunerConfig`` first to set the configuration in code;
without one, the tuner loads the default YAML configuration.

.. code-block:: cpp

   auto tuner = alpakaTune::makeTuner(alpakaTune::TunableBundle{...}, device);
   auto tuner = alpakaTune::makeTuner(config, alpakaTune::TunableBundle{...}, device, "n=4096");

Context arguments are the device, an alpaka API or device kind, a string, and
at most one ``customMetric`` token. Tuners with different context arguments
keep separate measurements and histories.

.. doxygenclass:: alpakaTune::Tuner
   :members:

Configuration
-------------

:doc:`configuration` describes the YAML form of these settings.

.. doxygenstruct:: alpakaTune::TunerConfig
   :members:

.. doxygenstruct:: alpakaTune::HistoryConfig
   :members:

.. doxygenstruct:: alpakaTune::CompleteHistoryConfig
   :members:

.. doxygenstruct:: alpakaTune::QueueConfig
   :members:

.. doxygenstruct:: alpakaTune::BudgetConfig
   :members:

.. doxygenstruct:: alpakaTune::WeightedMetricConfig
   :members:

.. doxygenstruct:: alpakaTune::SpaceConfig
   :members:

.. doxygenenum:: alpakaTune::ExplorationPolicy

.. doxygenenum:: alpakaTune::SelectionPolicy

.. doxygenenum:: alpakaTune::Metric

.. doxygenenum:: alpakaTune::StrategyKind

Launch information
------------------

``Tuner::info`` and ``Tuner::enqueueObserved`` report what the tuner selected
and measured. ``Tuner::history`` returns the recent launches.

.. doxygenstruct:: alpakaTune::TunerInfo
   :members:

.. doxygenstruct:: alpakaTune::LaunchObservation
   :members:

.. doxygenstruct:: alpakaTune::ExecutedConfiguration
   :members:

.. doxygenclass:: alpakaTune::ConfigurationValidity
   :members:

.. doxygenstruct:: alpakaTune::ExecutionRuntimeSummary
   :members:

.. doxygenstruct:: alpakaTune::BudgetInfo
   :members:

.. doxygenstruct:: alpakaTune::InstrumentationOverheadWarning
   :members:

.. doxygenenum:: alpakaTune::TunerCompletionReason

.. doxygenenum:: alpakaTune::LaunchPurpose

.. doxygenenum:: alpakaTune::RuntimeMeasurementSource

.. doxygenenum:: alpakaTune::TuningMetricKind

Custom strategies
-----------------

:doc:`strategies` shows how to write, register and select a strategy.

.. doxygenclass:: alpakaTune::ParameterStrategy
   :members:

.. doxygenclass:: alpakaTune::StrategyContext
   :members:

.. doxygenstruct:: alpakaTune::StrategySetup
   :members:

.. doxygenstruct:: alpakaTune::TuningProblem
   :members:

.. doxygenstruct:: alpakaTune::TuningDimension
   :members:

.. doxygenstruct:: alpakaTune::TuningDevice
   :members:

.. doxygenstruct:: alpakaTune::CustomStrategy
   :members:

.. doxygenstruct:: alpakaTune::RuntimeObservation
   :members:

.. doxygenenum:: alpakaTune::TuningDimensionKind

.. doxygenenum:: alpakaTune::ConfigurationState

.. doxygenenum:: alpakaTune::RuntimeComparison

.. doxygenenum:: alpakaTune::RecommendationDisposition

.. doxygentypedef:: alpakaTune::StrategyOptions

.. doxygentypedef:: alpakaTune::StrategyFactory

.. doxygentypedef:: alpakaTune::ParameterConfiguration

.. doxygenfunction:: alpakaTune::registerStrategy

.. doxygenfunction:: alpakaTune::registeredStrategyNames

Persistence
-----------

:doc:`persistence` describes the history files.

.. doxygenfunction:: alpakaTune::flushPersistence

Version
-------

``<alpakaTune/version.hpp>`` also defines ``ALPAKA_TUNE_VERSION_MAJOR``,
``ALPAKA_TUNE_VERSION_MINOR`` and ``ALPAKA_TUNE_VERSION_PATCH``.

.. doxygendefine:: ALPAKA_TUNE_VERSION

.. doxygenvariable:: alpakaTune::version
