// Provides TN_ASSERT, a check for conditions that must always be true.
// It is live in debug builds and compiled out in simulation builds.

#pragma once

#include <cstdio>
#include <cstdlib>
#include <print>
#include <source_location>
#include <string_view>

namespace tn::detail
{
	/** @brief Prints a failed TN_ASSERT and aborts; called only by the macro. */
	[[noreturn]] inline void assert_fail(std::string_view condition, std::string_view message,
	                                     const std::source_location where = std::source_location::current())
	{
		std::println(stderr, "TN_ASSERT failed: {} - {} at {}:{}", condition, message, where.file_name(),
		             where.line());

		std::abort();
	}
}

#ifdef TN_CHECKS
/** @brief Aborts with `message` if `condition` is false; the condition is not evaluated in simulation. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): needs #condition and must vanish in simulation
#define TN_ASSERT(condition, message)                                                                        \
	((condition) ? static_cast<void>(0) : ::tn::detail::assert_fail(#condition, message))
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): must vanish in simulation
#define TN_ASSERT(condition, message) static_cast<void>(0)
#endif
