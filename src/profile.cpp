// Implements the scope timers of profile.hpp: per-thread statistics and the CSV written at exit.

#include "tn/profile.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <unistd.h>

#include "tn/assert.hpp"
#include "tn/build_info.hpp"

#ifndef TN_REPO_DIR
#error "TN_REPO_DIR must be set by CMake: profiles are written under the repository."
#endif

namespace tn::profile
{
	// ---- Internals: used only in this file, by the public functions at the end ----
	namespace
	{
		/** @brief Running statistics of one scope on one thread. */
		struct Stats
		{
			std::int64_t count = 0;
			double total_s = 0.0;
			double self_s = 0.0;
			double mean_s = 0.0;
			double m2_s2 = 0.0;          // sum of squared distances from the mean (Welford)
			int depth = 0;               // runs of this scope active on this thread now
			std::vector<SiteId> parents; // first seen first, no repeats

			/**
			 * @brief Adds one timed run; self time is added separately, because recursive runs have it too.
			 *
			 * @param run_s Time of the run.
			 */
			void add(const double run_s)
			{
				++count;
				total_s += run_s;
				// Welford's update: no large sums are subtracted, so short runs keep their precision.
				const double delta = run_s - mean_s;
				mean_s += delta / static_cast<double>(count);
				m2_s2 += delta * (run_s - mean_s);
			}

			/**
			 * @brief Sample standard deviation of the run times.
			 *
			 * @return 0 with fewer than two runs.
			 */
			[[nodiscard]] double stddev_s() const
			{
				return count > 1 ? std::sqrt(m2_s2 / static_cast<double>(count - 1)) : 0.0;
			}
		};

		/** @brief Everything one thread records; owned by the registry so it outlives the thread. */
		struct ThreadData
		{
			std::size_t index = 0;
			std::vector<Stats> stats;      // indexed by SiteId
			ScopeTimer* current = nullptr; // innermost running timer on this thread

			/**
			 * @brief The statistics of `site`, created on first use.
			 *
			 * @param site Scope id from get_site_id.
			 * @return Statistics of `site` on this thread.
			 */
			Stats& at(const SiteId site)
			{
				if (site >= stats.size())
				{
					stats.resize(site + 1);
				}
				return stats.at(site);
			}
		};

		/** @brief Process-wide state: scope names, one ThreadData per thread, output settings. */
		class Registry
		{
		public:
			Registry() : folder_(std::filesystem::path(TN_REPO_DIR) / "profiles" / run_name())
			{
			}

			Registry(const Registry&) = delete;
			Registry& operator=(const Registry&) = delete;
			Registry(Registry&&) = delete;
			Registry& operator=(Registry&&) = delete;

			/** @brief Writes the profile file at exit when profiling is compiled in. */
			~Registry()
			{
				if constexpr (profiling_enabled)
				{
					// An exception must not leave a destructor run at exit: report it and lose the profile.
					try
					{
						write_file();
					}
					catch (const std::exception& exception)
					{
						std::println(stderr, "profile: not written: {}", exception.what());
					}
				}
			}

			/**
			 * @brief The one registry; created on first use, destroyed at exit.
			 *
			 * @return The registry.
			 */
			static Registry& instance()
			{
				static Registry registry;
				return registry;
			}

			/**
			 * @brief See tn::profile::get_site_id.
			 *
			 * @param name Scope name.
			 * @return Its id.
			 */
			SiteId site_id(const std::string_view name)
			{
				TN_ASSERT(is_scope_name(name), "scope names must not contain CSV separators");
				const std::scoped_lock lock(mutex_);
				const auto found = std::ranges::find(names_, name);
				if (found != names_.end())
				{
					return static_cast<SiteId>(found - names_.begin());
				}
				names_.push_back(name);
				return names_.size() - 1;
			}

			/**
			 * @brief A new ThreadData for the calling thread.
			 *
			 * @return Storage that stays valid until exit.
			 */
			ThreadData& add_thread()
			{
				const std::scoped_lock lock(mutex_);
				threads_.push_back(std::make_unique<ThreadData>());
				threads_.back()->index = threads_.size() - 1;
				return *threads_.back();
			}

			/**
			 * @brief See tn::profile::get_rows.
			 *
			 * @return One row per scope and thread that ran it.
			 */
			std::vector<Row> rows()
			{
				const std::scoped_lock lock(mutex_);
				std::vector<Row> result;
				for (const auto& thread : threads_)
				{
					for (SiteId site = 0; site < thread->stats.size(); ++site)
					{
						const Stats& stats = thread->stats.at(site);
						if (stats.count == 0)
						{
							continue;
						}
						Row row{
							.thread = thread->index,
							.scope = names_.at(site),
							.parents = {},
							.count = stats.count,
							.total_s = stats.total_s,
							.self_s = stats.self_s,
							.mean_s = stats.mean_s,
							.stddev_s = stats.stddev_s(),
						};
						for (const SiteId parent : stats.parents)
						{
							row.parents.push_back(names_.at(parent));
						}
						result.push_back(std::move(row));
					}
				}
				return result;
			}

			/**
			 * @brief See tn::profile::set_folder.
			 *
			 * @param folder Folder for the profile file.
			 * @return false if the profile could not be written there.
			 */
			bool set_folder(const std::string_view folder)
			{
				if (folder.empty()) // absolute("") can be the working directory
				{
					std::println(stderr, "profile: the folder name is empty");
					return false;
				}
				// Under MPI several ranks create the same folder at once, and the ones that lose the race get
				// an error; so the error is ignored and only the result is checked.
				std::error_code ignored;
				const std::filesystem::path path = std::filesystem::absolute(folder, ignored);
				std::filesystem::create_directories(path, ignored);
				if (!std::filesystem::is_directory(path, ignored))
				{
					std::println(stderr, "profile: cannot create the folder {}", folder);
					return false;
				}
				if (::access(path.c_str(), W_OK | X_OK) != 0)
				{
					std::println(stderr, "profile: cannot write in the folder {}", folder);
					return false;
				}
				// Files of an earlier run with more ranks would be read as part of this one.
				if (has_profile(path))
				{
					std::println(stderr, "profile: the folder {} already has a profile", folder);
					return false;
				}
				const std::scoped_lock lock(mutex_);
				folder_ = path;
				if (rank_ == 0)
				{
					std::println(stderr, "profile folder: {}", folder_.string());
				}
				return true;
			}

			/**
			 * @brief See tn::profile::set_rank.
			 *
			 * @param rank MPI rank.
			 */
			void set_rank(const int rank)
			{
				const std::scoped_lock lock(mutex_);
				rank_ = rank;
			}

		private:
			/**
			 * @brief Folder name of this run: the current time in UTC, and the process id, because several
			 * runs can start in the same second.
			 *
			 * @return e.g. `2026-12-20_14-05-09_4242`.
			 */
			static std::string run_name()
			{
				const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
				return std::format("{:%Y-%m-%d_%H-%M-%S}_{}", now, ::getpid());
			}

			/**
			 * @brief Whether a run already wrote its profile in `folder`.
			 *
			 * @param folder An existing folder.
			 * @return true if it has a `profile_rank<rank>.csv` of any rank.
			 */
			static bool has_profile(const std::filesystem::path& folder)
			{
				std::error_code ignored;
				const auto is_profile = [](const std::filesystem::directory_entry& entry)
				{
					const std::string name = entry.path().filename().string();
					return name.starts_with("profile_rank") && name.ends_with(".csv");
				};
				return std::ranges::any_of(std::filesystem::directory_iterator(folder, ignored), is_profile);
			}

			/** @brief Writes `<folder>/profile_rank<rank>.csv`; rank 0 also prints the top scopes. */
			void write_file()
			{
				// A run that timed nothing (e.g. --help, or a failed start) leaves no file and no folder.
				const std::vector<Row> all = rows();
				if (all.empty())
				{
					return;
				}
				std::error_code ignored;
				std::filesystem::create_directories(folder_, ignored);
				const std::filesystem::path file = folder_ / std::format("profile_rank{}.csv", rank_);
				std::ofstream out(file);
				if (!out)
				{
					std::println(stderr, "profile: cannot write {}", file.string());
					return;
				}
				write_csv(out);
				out.close(); // flushes, so a full disk shows up here
				if (!out)
				{
					std::println(stderr, "profile: writing {} failed, the file is incomplete", file.string());
					return;
				}

				if (rank_ != 0)
				{
					return;
				}
				std::vector<Row> top; // one row per scope, summed over threads
				for (const Row& row : all)
				{
					const auto found = std::ranges::find(top, row.scope, &Row::scope);
					if (found == top.end())
					{
						top.push_back(row);
						continue;
					}
					found->count += row.count;
					found->self_s += row.self_s;
				}
				std::ranges::sort(top, std::ranges::greater{}, &Row::self_s);
				constexpr std::size_t shown = 10; // a quick look; the CSV has every scope
				std::println(stderr, "profile written to {}\n{:>12} {:>10}  scope", file.string(), "self [s]",
				             "count");
				for (const Row& row : top | std::views::take(shown))
				{
					std::println(stderr, "{:>12.6f} {:>10}  {}", row.self_s, row.count, row.scope);
				}
			}

			std::mutex mutex_;
			std::vector<std::string_view> names_;              // indexed by SiteId
			std::vector<std::unique_ptr<ThreadData>> threads_; // indexed by thread number
			std::filesystem::path folder_;
			int rank_ = 0;
		};

		/**
		 * @brief The calling thread's data, registered on its first scope.
		 *
		 * @return Data that stays valid until exit, even after the thread ends.
		 */
		ThreadData& this_thread()
		{
			thread_local ThreadData* const data = &Registry::instance().add_thread();
			return *data;
		}
	}

	// ---- Public functions, declared in profile.hpp ----
	SiteId get_site_id(const std::string_view name)
	{
		return Registry::instance().site_id(name);
	}

	std::vector<Row> get_rows()
	{
		return Registry::instance().rows();
	}

	void write_csv(std::ostream& out)
	{
		out << "thread,scope,parents,count,total_s,self_s,mean_s,stddev_s\n";
		for (const Row& row : get_rows())
		{
			std::string parents;
			for (const std::string_view parent : row.parents)
			{
				parents += parents.empty() ? "" : ";";
				parents += parent;
			}
			out << std::format("{},{},{},{},{},{},{},{}\n", row.thread, row.scope, parents, row.count,
			                   row.total_s, row.self_s, row.mean_s, row.stddev_s);
		}
	}

	bool set_folder(const std::string_view folder)
	{
		return Registry::instance().set_folder(folder);
	}

	void set_rank(const int rank)
	{
		Registry::instance().set_rank(rank);
	}

	ScopeTimer::ScopeTimer(const SiteId site) : site_(site), parent_(this_thread().current)
	{
		ThreadData& data = this_thread();
		Stats& stats = data.at(site);
		outermost_ = stats.depth == 0;
		++stats.depth;
		data.current = this;
		// Read the clock last, so the bookkeeping above is not part of the measured time.
		start_ = Clock::now();
	}

	// Only adding a new parent can throw (out of memory); running out of memory while profiling ends
	// the program anyway.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above
	ScopeTimer::~ScopeTimer()
	{
		// Read the clock first, so the bookkeeping below is not part of the measured time.
		const Seconds elapsed = Clock::now() - start_;
		ThreadData& data = this_thread();
		// The constructor already sized `stats` for site_; at() would add a check to every scope.
		// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access): see above
		Stats& stats = data.stats[site_];
		--stats.depth;
		data.current = parent_;

		// Also for a recursive run: its own work belongs to its scope, not to the scope that called it.
		stats.self_s += (elapsed - nested_).count();
		if (parent_ != nullptr)
		{
			parent_->nested_ += elapsed;
		}
		if (!outermost_)
		{
			return; // not a separate run: the outermost run's total already contains it
		}

		stats.add(elapsed.count());
		if (parent_ != nullptr && std::ranges::find(stats.parents, parent_->site_) == stats.parents.end())
		{
			stats.parents.push_back(parent_->site_);
		}
	}
}
