// Tests the profiler's bookkeeping: counts, self time, parents, recursion, threads, CSV output and folder.
// Profiling is off in debug, so the tests drive ScopeTimer directly instead of TN_PROFILE_SCOPE.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <doctest/doctest.h>

#include "tn/profile.hpp"

namespace
{
	// The registry is shared by all tests, so every test uses its own scope names.
	std::vector<tn::profile::Row> rows_named(const std::string_view scope)
	{
		std::vector<tn::profile::Row> found;
		std::ranges::copy_if(tn::profile::get_rows(), std::back_inserter(found),
		                     [scope](const tn::profile::Row& row) { return row.scope == scope; });
		return found;
	}

	// The single row of `scope`; fails the test if there is not exactly one.
	tn::profile::Row only_row(const std::string_view scope)
	{
		std::vector<tn::profile::Row> found = rows_named(scope);
		REQUIRE(found.size() == 1);
		return found.front();
	}

	// Empty scopes last almost nothing, so any self time would match; real work makes wrong sums visible.
	constexpr auto work = std::chrono::milliseconds(5);

	// Runs `site` recursively `depth` more times; only the innermost run does work.
	void recurse(const tn::profile::SiteId site, const int depth)
	{
		const tn::profile::ScopeTimer timer{site};
		if (depth > 0)
		{
			recurse(site, depth - 1);
		}
		else
		{
			std::this_thread::sleep_for(work);
		}
	}
}

TEST_CASE("the same name always gets the same id")
{
	CHECK(tn::profile::get_site_id("test.id") == tn::profile::get_site_id("test.id"));
	CHECK(tn::profile::get_site_id("test.id") != tn::profile::get_site_id("test.id.other"));
}

TEST_CASE("every run is counted")
{
	const auto site = tn::profile::get_site_id("test.count");
	for (int i = 0; i < 5; ++i)
	{
		const tn::profile::ScopeTimer timer{site};
	}

	const auto row = only_row("test.count");
	CHECK(row.thread == 0);
	CHECK(row.count == 5);
	CHECK(row.total_s >= 0.0);
	CHECK(row.mean_s == doctest::Approx(row.total_s / 5.0));
}

TEST_CASE("a nested scope is subtracted from its parent's self time")
{
	const auto outer_site = tn::profile::get_site_id("test.nest.outer");
	const auto inner_site = tn::profile::get_site_id("test.nest.inner");
	{
		const tn::profile::ScopeTimer outer{outer_site};
		const tn::profile::ScopeTimer inner{inner_site};
		std::this_thread::sleep_for(work);
	}

	const auto outer = only_row("test.nest.outer");
	const auto inner = only_row("test.nest.inner");
	CHECK(inner.total_s >= 0.005);
	CHECK(outer.self_s < inner.total_s / 10.0);
	CHECK(outer.self_s == doctest::Approx(outer.total_s - inner.total_s));
	CHECK(inner.self_s == doctest::Approx(inner.total_s));
	CHECK(outer.parents.empty());
	CHECK(inner.parents == std::vector<std::string_view>{"test.nest.outer"});
}

TEST_CASE("parents are listed once each, first seen first")
{
	const auto first = tn::profile::get_site_id("test.parents.first");
	const auto second = tn::profile::get_site_id("test.parents.second");
	const auto child = tn::profile::get_site_id("test.parents.child");
	for (const auto parent : {second, first, second})
	{
		const tn::profile::ScopeTimer outer{parent};
		const tn::profile::ScopeTimer inner{child};
	}

	const auto row = only_row("test.parents.child");
	CHECK(row.count == 3);
	CHECK(row.parents == std::vector<std::string_view>{"test.parents.second", "test.parents.first"});
}

TEST_CASE("a recursive scope is timed once, by its outermost run")
{
	recurse(tn::profile::get_site_id("test.recursion"), 4);

	const auto row = only_row("test.recursion");
	CHECK(row.count == 1);
	CHECK(row.total_s >= 0.005);
	CHECK(row.self_s == doctest::Approx(row.total_s));
	CHECK(row.parents.empty());
}

TEST_CASE("a run that recurses through another scope keeps its own work")
{
	const auto outer_site = tn::profile::get_site_id("test.mutual.outer");
	const auto between_site = tn::profile::get_site_id("test.mutual.between");
	{
		const tn::profile::ScopeTimer outer{outer_site};
		const tn::profile::ScopeTimer between{between_site};
		const tn::profile::ScopeTimer again{outer_site};
		std::this_thread::sleep_for(work);
	}

	const auto outer = only_row("test.mutual.outer");
	const auto between = only_row("test.mutual.between");
	CHECK(outer.count == 1);
	CHECK(outer.self_s >= 0.005);
	CHECK(between.self_s < outer.self_s / 10.0);
	CHECK(outer.self_s + between.self_s == doctest::Approx(outer.total_s));
}

TEST_CASE("scope names cannot contain CSV separators")
{
	CHECK(tn::profile::is_scope_name("test.name"));
	for (const std::string_view name : {"a,b", "a;b", "a\"b", "a\nb"})
	{
		CHECK_FALSE(tn::profile::is_scope_name(name));
	}
}

TEST_CASE("the standard deviation is the sample one (n - 1)")
{
	const auto site = tn::profile::get_site_id("test.spread");
	{
		const tn::profile::ScopeTimer instant{site};
	}
	{
		const tn::profile::ScopeTimer slow{site};
		std::this_thread::sleep_for(work);
	}

	// With runs of about 0 and x: mean = x / 2, sample deviation = x / sqrt(2), so their ratio is sqrt(2).
	const auto row = only_row("test.spread");
	CHECK(row.count == 2);
	CHECK(row.stddev_s / row.mean_s == doctest::Approx(std::sqrt(2.0)).epsilon(0.02));
}

TEST_CASE("a single run has no spread")
{
	{
		const tn::profile::ScopeTimer timer{tn::profile::get_site_id("test.single")};
	}

	const auto row = only_row("test.single");
	CHECK(row.stddev_s == 0.0);
	CHECK(row.mean_s == doctest::Approx(row.total_s));
}

TEST_CASE("each thread records separately and its data outlives the thread")
{
	const auto site = tn::profile::get_site_id("test.thread");
	std::thread worker([site] { const tn::profile::ScopeTimer timer{site}; });
	worker.join();

	const auto row = only_row("test.thread");
	CHECK(row.thread != 0);
	CHECK(row.count == 1);
	CHECK(row.parents.empty());
}

TEST_CASE("threads recording at the same time do not mix their counts")
{
	constexpr int thread_count = 4;
	constexpr int runs = 1000;
	std::vector<std::thread> workers;
	workers.reserve(thread_count);
	for (int i = 0; i < thread_count; ++i)
	{
		workers.emplace_back(
			[]
			{
				// Every thread also asks for the id at the same time, as TN_PROFILE_SCOPE call sites do.
				const auto site = tn::profile::get_site_id("test.threads.many");
				for (int run = 0; run < runs; ++run)
				{
					const tn::profile::ScopeTimer timer{site};
				}
			});
	}
	for (std::thread& worker : workers)
	{
		worker.join();
	}

	const auto rows = rows_named("test.threads.many");
	CHECK(rows.size() == thread_count);
	CHECK(std::ranges::all_of(rows, [](const tn::profile::Row& row) { return row.count == runs; }));
}

TEST_CASE("the CSV has the documented header and joins parents with ';'")
{
	const auto first = tn::profile::get_site_id("test.csv.first");
	const auto second = tn::profile::get_site_id("test.csv.second");
	const auto child = tn::profile::get_site_id("test.csv.child");
	for (const auto parent : {first, second})
	{
		const tn::profile::ScopeTimer outer{parent};
		const tn::profile::ScopeTimer inner{child};
	}

	std::ostringstream out;
	tn::profile::write_csv(out);
	const std::string csv = out.str();

	CHECK(csv.starts_with("thread,scope,parents,count,total_s,self_s,mean_s,stddev_s\n"));
	CHECK(csv.find("\n0,test.csv.child,test.csv.first;test.csv.second,2,") != std::string::npos);
}

TEST_CASE("set_folder creates the folder")
{
	const auto folder = std::filesystem::temp_directory_path() / "tn_test_profile" / "run";
	std::filesystem::remove_all(folder.parent_path());

	CHECK(tn::profile::set_folder(folder.string()));
	CHECK(std::filesystem::is_directory(folder));

	std::filesystem::remove_all(folder.parent_path());
}

TEST_CASE("set_folder reports a folder that cannot be created")
{
	// A folder cannot be created inside a regular file.
	const auto file = std::filesystem::temp_directory_path() / "tn_test_profile_file";
	std::ofstream{file} << "not a folder";

	CHECK_FALSE(tn::profile::set_folder((file / "run").string()));

	std::filesystem::remove(file);
}

TEST_CASE("set_folder rejects an empty name")
{
	CHECK_FALSE(tn::profile::set_folder(""));
}

TEST_CASE("set_folder rejects a folder that already has a profile")
{
	const auto folder = std::filesystem::temp_directory_path() / "tn_test_profile_used";
	std::filesystem::create_directories(folder);
	std::ofstream{folder / "profile_rank7.csv"} << "an earlier run";

	CHECK_FALSE(tn::profile::set_folder(folder.string()));

	std::filesystem::remove_all(folder);
}

TEST_CASE("set_folder rejects a folder that cannot be written to")
{
	const auto folder = std::filesystem::temp_directory_path() / "tn_test_profile_read_only";
	std::filesystem::create_directories(folder);
	std::filesystem::permissions(folder,
	                             std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

	CHECK_FALSE(tn::profile::set_folder(folder.string()));

	std::filesystem::permissions(folder, std::filesystem::perms::owner_all);
	std::filesystem::remove_all(folder);
}
