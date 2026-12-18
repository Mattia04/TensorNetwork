// Tests TN_ASSERT (see include/tn/assert.hpp)

#include <doctest/doctest.h>

#include "tn/assert.hpp"

TEST_CASE("TN_ASSERT passes when condition is true")
{
	// A true condition must not abort: if it did, the whole test run would crash here.
	TN_ASSERT(true, "a true condition must pass");
}

TEST_CASE("TN_ASSERT evaluates the condition exactly once")
{
	// The condition runs exactly once, so a check can never repeat or skip work in debug.
	int calls = 0;
	auto count = [&calls]
	{
		++calls;
		return true;
	};

	TN_ASSERT(count(), "count() returns true");

	CHECK(calls == 1);
}

namespace
{
	// Halves an even number; TN_ASSERT guards the precondition, so it can be used in a constant expression.
	constexpr int half(const int value)
	{
		TN_ASSERT(value % 2 == 0, "value must be even");
		return value / 2;
	}
}

// Checked at compile time: the build fails if TN_ASSERT cannot run in a constant expression.
static_assert(half(4) == 2, "half(4) should be 2");

TEST_CASE("TN_ASSERT works in constant expressions")
{
	CHECK(half(4) == 2);
}
