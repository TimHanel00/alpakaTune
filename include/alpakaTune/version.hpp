// Copyright 2026 Tim Hanel
// SPDX-License-Identifier: MPL-2.0

#pragma once

/** @file
 * Version of the alpakaTune headers. CMake checks that it equals the project version.
 */

#define ALPAKA_TUNE_VERSION_MAJOR 0
#define ALPAKA_TUNE_VERSION_MINOR 1
#define ALPAKA_TUNE_VERSION_PATCH 0

/** The version as one comparable number: major * 10000 + minor * 100 + patch. */
#define ALPAKA_TUNE_VERSION                                                                                           \
    (ALPAKA_TUNE_VERSION_MAJOR * 10000 + ALPAKA_TUNE_VERSION_MINOR * 100 + ALPAKA_TUNE_VERSION_PATCH)

namespace alpakaTune
{
    /** The version as text, for example "0.1.0". */
    inline constexpr char version[] = "0.1.0";
} // namespace alpakaTune
