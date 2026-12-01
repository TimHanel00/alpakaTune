# Copyright 2026 Tim Hanel
# SPDX-License-Identifier: MPL-2.0
"""Offline CMake regression: the tuner owns alpaka, metrics reuses it."""

import argparse
import pathlib
import subprocess
import tempfile


ROOT = pathlib.Path(__file__).resolve().parents[1]


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(result.stdout)


def parse_arguments():
    """The enclosing build passes its own tools, so the test needs nothing else on the PATH."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", default="cmake", help="CMake executable")
    parser.add_argument("--generator", default="", help="CMake generator; empty selects CMake's default")
    parser.add_argument("--make-program", default="", help="Build program of the generator")
    parser.add_argument("--cxx-compiler", default="", help="C++ compiler")
    return parser.parse_args()


def main():
    arguments = parse_arguments()
    toolchain = []
    if arguments.generator:
        toolchain += ["-G", arguments.generator]
    if arguments.make_program:
        toolchain.append(f"-DCMAKE_MAKE_PROGRAM={arguments.make_program}")
    if arguments.cxx_compiler:
        toolchain.append(f"-DCMAKE_CXX_COMPILER={arguments.cxx_compiler}")
    with tempfile.TemporaryDirectory(prefix="alpakaTune-dependencies-") as temporary:
        directory = pathlib.Path(temporary)
        for owner, version in (("standalone", 1),):
            source = directory / owner
            source.mkdir()
            (source / "owner.hpp").write_text(f"#define ALPAKA_OWNER {version}\n")
            (source / "CMakeLists.txt").write_text(
                f"""cmake_minimum_required(VERSION 3.25)
project({owner} LANGUAGES CXX)
add_library(alpaka INTERFACE)
add_library(alpaka::alpaka ALIAS alpaka)
target_include_directories(alpaka INTERFACE "${{CMAKE_CURRENT_SOURCE_DIR}}")
set_property(TARGET alpaka PROPERTY TEST_OWNER "{owner}")
"""
            )
        # The fake metrics project mirrors alpakaMetrics: it only fetches alpaka
        # when no alpaka::alpaka target exists, so it must reuse the tuner's.
        metrics = directory / "metrics_project"
        metrics.mkdir()
        (metrics / "CMakeLists.txt").write_text(
            """cmake_minimum_required(VERSION 3.25)
project(metrics_project LANGUAGES CXX)
if(NOT FETCHCONTENT_TRY_FIND_PACKAGE_MODE STREQUAL "NEVER")
  message(FATAL_ERROR "Pinned metrics must not be replaced by automatic package discovery")
endif()
if(NOT FETCHCONTENT_BASE_DIR MATCHES "/_deps/metrics$")
  message(FATAL_ERROR "Metrics dependencies must have a separate directory")
endif()
if(NOT TARGET alpaka::alpaka)
  message(FATAL_ERROR "Metrics must reuse the tuner's alpaka")
endif()
add_library(metrics INTERFACE)
add_library(alpakaMetrics::alpakaMetrics ALIAS metrics)
target_link_libraries(metrics INTERFACE alpaka::alpaka)
"""
        )
        project = directory / "project"
        project.mkdir()
        (project / "main.cpp.in").write_text(
            '#include <owner.hpp>\nstatic_assert(ALPAKA_OWNER == @expected@);\nint main() {}\n'
        )
        (project / "CMakeLists.txt").write_text(
            f"""cmake_minimum_required(VERSION 3.25)
project(switching LANGUAGES CXX)
option(alpakaTune_DEP_METRICS "" OFF)
include("{ROOT / 'cmake/Dependencies.cmake'}")
get_target_property(owner alpaka TEST_OWNER)
set(expected 1)
if(NOT owner STREQUAL "standalone")
  message(FATAL_ERROR "The tuner did not own alpaka")
endif()
if(alpakaTune_DEP_METRICS AND NOT TARGET alpakaMetrics::alpakaMetrics)
  message(FATAL_ERROR "Enabled metrics was not active")
endif()
if(NOT alpakaTune_DEP_METRICS AND TARGET alpakaMetrics::alpakaMetrics)
  message(FATAL_ERROR "Disabled metrics was still active")
endif()
configure_file(main.cpp.in main.cpp @ONLY)
add_executable(consumer "${{CMAKE_CURRENT_BINARY_DIR}}/main.cpp")
target_link_libraries(consumer PRIVATE alpaka::alpaka)
"""
        )
        build = directory / "build"
        for enabled in ("OFF", "ON", "OFF", "ON"):
            run(
                arguments.cmake, "-S", str(project), "-B", str(build), *toolchain,
                f"-DalpakaTune_DEP_METRICS={enabled}",
                f"-DFETCHCONTENT_SOURCE_DIR_ALPAKA={directory / 'standalone'}",
                f"-DFETCHCONTENT_SOURCE_DIR_ALPAKAMETRICS={metrics}",
                "-DFETCHCONTENT_TRY_FIND_PACKAGE_MODE=ALWAYS",
            )
            run(arguments.cmake, "--build", str(build))
            run(str(build / "consumer"))
    print("OFF -> ON -> OFF -> ON rebuilt with the tuner's alpaka")


if __name__ == "__main__":
    main()
