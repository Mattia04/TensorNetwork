// Tests the build information (see include/tn/build_info.hpp)

#include <doctest/doctest.h>

#include "tn/build_info.hpp"

static_assert(tn::build_mode == tn::BuildMode::debug, "tn::build_mode should be debug");
static_assert(tn::build_mode_name() == "debug", "tn::build_mode_name() should be 'debug'");

TEST_CASE("debug build: checks on, profiling off")
{
	CHECK(tn::checks_enabled);
	CHECK_FALSE(tn::profiling_enabled);
}
