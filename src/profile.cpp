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
			 * @brief Adds one timed run.
			 *
			 * @param run_s Time of the run.
			 * @param self_run_s Time of the run outside directly nested scopes.
			 */
			void add(const double run_s, const double self_run_s)
			{
				++count;
				total_s += run_s;
				self_s += self_run_s;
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
			Registry() : folder_(std::filesystem::path(TN_REPO_DIR) / "profiles" / start_time())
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
				TN_ASSERT(name.find_first_of(",;\"\n") == std::string_view::npos,
				          "scope names must not contain CSV separators");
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
			 * @return false if it cannot be created.
			 */
			bool set_folder(const std::string_view folder)
			{
				// Under MPI several ranks create the same folder at once, and the ones that lose the race get
				// an error; so the error is ignored and only the result is checked.
				std::error_code ignored;
				const std::filesystem::path path = std::filesystem::absolute(folder, ignored);
				std::filesystem::create_directories(path, ignored);
				if (path.empty() || !std::filesystem::is_directory(path, ignored))
				{
					std::println(stderr, "profile: cannot create the folder {}", folder);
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
			 * @brief The current time as a folder name, in UTC so every machine of a run agrees.
			 *
			 * @return e.g. `2026-12-20_14-05-09`.
			 */
			static std::string start_time()
			{
				const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
				return std::format("{:%Y-%m-%d_%H-%M-%S}", now);
			}

			/** @brief Writes `<folder>/profile_rank<rank>.csv`; rank 0 also prints the top scopes. */
			void write_file()
			{
				// A run that timed nothing (e.g. --help, or a failed start) leaves no file and no folder.
				if (threads_.empty())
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

				if (rank_ != 0)
				{
					return;
				}
				std::vector<Row> top = rows();
				std::ranges::sort(top, std::ranges::greater{}, &Row::self_s);
				constexpr std::size_t shown = 10; // a quick look; the CSV has every scope
				std::println(stderr, "profile written to {}\n{:>12} {:>10} {:>7}  scope", file.string(),
				             "self [s]", "count", "thread");
				for (const Row& row : top | std::views::take(shown))
				{
					std::println(stderr, "{:>12.6f} {:>10} {:>7}  {}", row.self_s, row.count, row.thread,
					             row.scope);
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

		if (!outermost_)
		{
			// A recursive run is not a separate run: its own time stays with the enclosing run, only the
			// time of its nested scopes is passed up as nested.
			if (parent_ != nullptr)
			{
				parent_->nested_ += nested_;
			}
			return;
		}

		stats.add(elapsed.count(), (elapsed - nested_).count());
		if (parent_ != nullptr)
		{
			parent_->nested_ += elapsed;
			if (std::ranges::find(stats.parents, parent_->site_) == stats.parents.end())
			{
				stats.parents.push_back(parent_->site_);
			}
		}
	}
}
