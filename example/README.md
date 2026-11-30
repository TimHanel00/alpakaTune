# Running the tuning examples

Build the examples together with the library and run one of them:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DalpakaTune_BUILD_EXAMPLES=ON
cmake --build build --target alpakaTune_vectorAdd
build/example/vectorAdd/alpakaTune_vectorAdd
```

Each program visits every backend that alpaka enabled in the build. `--backend api:deviceKind` and
`--executor name` restrict a run to one of them, for example `--backend cuda:nvidiaGpu --executor gpuCuda`.

| Example | What it tunes |
| --- | --- |
| [vectorAdd](vectorAdd) | Frame count and frame extent of a vector addition; the smallest tuned program. |
| [boundaryIter](boundaryIter), [grayScale](grayScale/README.md), [randomInit](randomInit) | Frame count and frame extent of other one-kernel workloads. |
| [scan](scan/README.md) | Launch shapes of several kernels and a choice between kernel types. |
| [matrixMultiplication](matrixMultiplication/README.md) | Six parameters of a blocked matrix product, most of them compile-time values. |
| [heatEquation2D](heatEquation2D), [nBody](nBody/README.md) | A tile extent chosen among compiled alternatives inside a time-stepping simulation. |
| [postEvaluation](postEvaluation) | A term count whose results the application validates after each launch. |
| [adaptivePi](adaptivePi/README.md) | Accuracy under a runtime limit, or runtime under an accuracy limit, with an application-defined metric. |
| [tuneTheTuner](tuneTheTuner) | Queue and strategy settings of an inner tuner, tuned by an outer one. |
| [tutorial](tutorial/README.md) | The steps of the alpaka tutorial; steps 05 to 07 launch their kernels through a tuner. |
| [heatEquation](heatEquation/README.md) | A showcase that exports compiled stencil winners, with CPU and GPU runtime and roofline comparisons. |
| [matmul](matmul/README.md) | A completed FP32 GEMM optimization: the configurations a tuning run selected, compiled into a library call and compared with the baseline and cuBLAS. It contains no tuner. |

`alpaka-ls` and `vendorApi` are alpaka programs ported without changes; they contain no tuner.

alpakaTune is a library inside these applications; it does not own their main
loop. Every application decides independently how often its kernel is needed.
The examples use the following teaching pattern:

```cpp
auto tuner = alpakaTune::makeTuner(
    alpakaTune::TunableBundle{alpakaTune::tuneNumFrames(
        alpakaTune::generate::linSpace(Vec{1u}, Vec{64u}, Vec{1u}))},
    device, "my-kernel"); // restrict the tuning context to this device

constexpr std::size_t minimumExecutions = 50'000u;
for (std::size_t runs = 0u; runs < minimumExecutions || !tuner.completed(); ++runs)
    tuner.enqueue(queue, frameSpec, Kernel{}, args...);
```

The tunables are given to `makeTuner`, the remaining arguments restrict the
tuning context, and the kernel and its arguments are passed to `enqueue`
exactly as to an alpaka queue.

This loop runs at least 50,000 launches and continues until the tuning-policy
goal is reached. In your application, use the loop required by your workload:
if it needs exactly `N` launches, run `N` iterations. Checking `completed()`
is optional.

The shipped configuration uses online exploration and adaptive selection,
with `maximum_executions: 40000` and `horizon: 40000`. The horizon schedules
admission and cooling; the execution limit ends exploration. `completed()` then
becomes true while adaptive selection keeps measuring known configurations.
The final 10,000 example launches demonstrate incumbent selection and periodic
probes without new search. Fixed selection instead locks its winner.

Offline exploration reports completion once compatible measurements are loaded.
It can use fixed replay or adaptive measurement of known configurations. The
application still owns its lifetime and should keep running as long as required.

`vectorAdd`, `grayScale`, and `matrixMultiplication` expose their application
minimum through their existing run-count command-line options. The heat-equation
and n-body examples keep their normal scientific time-step behavior unless an
explicit tuning-collection option is selected.
