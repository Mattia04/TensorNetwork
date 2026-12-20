// Which build the code was compiled in, as compile-time constants.

#pragma once

#include <cstdint>
#include <string_view>
#include <utility>

#if defined(TN_CHECKS) && defined(TN_PROFILE)
#error "TN_PROFILE requires the simulation build: timings under sanitizers and -O0 are meaningless."
#endif

namespace tn
{
	/** @brief The two builds: debug for correctness, simulation for real runs and timing. */
	enum class BuildMode : std::uint8_t
	{
		debug,
		simulation,
	};

	/** @brief The build this translation unit was compiled in. */
#ifdef TN_CHECKS
	inline constexpr BuildMode build_mode = BuildMode::debug;
#else
	inline constexpr BuildMode build_mode = BuildMode::simulation;
#endif

	/** @brief True when runtime checks (`TN_ASSERT`) are live. */
	inline constexpr bool checks_enabled = build_mode == BuildMode::debug;

	/** @brief True when `TN_PROFILE_SCOPE` records timings; never true in debug. */
#ifdef TN_PROFILE
	inline constexpr bool profiling_enabled = true;
#else
	inline constexpr bool profiling_enabled = false;
#endif

	/**
	 * @brief Name of the current build mode, e.g. for `--version`.
	 *
	 * @return `"debug"` or `"simulation"`.
	 */
	[[nodiscard]] constexpr std::string_view build_mode_name() noexcept
	{
		// no default: -Wswitch flags a BuildMode value added without a name
		switch (build_mode)
		{
		case BuildMode::debug:
			return "debug";
		case BuildMode::simulation:
			return "simulation";
		}
		std::unreachable();
	}

}
