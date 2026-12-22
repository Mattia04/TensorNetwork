// Scope timers: TN_PROFILE_SCOPE("name") times the rest of the enclosing block.
// Safe under OpenMP and MPI: each thread records into its own entries, each rank writes its own file.
// The classes are always compiled, so debug tests cover them; the macro is empty unless TN_PROFILE is set.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string_view>
#include <vector>

namespace tn::profile
{
	/** @brief Host clock that scopes are timed with. It's monotonic, and unaffected by changes to the system
	 * time. */
	using Clock = std::chrono::steady_clock;

	/** @brief Durations are independent of the clock that measured them. */
	using Seconds = std::chrono::duration<double>;

	/** @brief Index of one profiled scope name, the same on every thread */
	using SiteId = std::size_t;

	/**
	 * @brief Whether `name` can be a scope name: the CSV is written without quoting.
	 *
	 * @param name Name to check.
	 * @return false if it contains `,`, `;`, `"` or a newline.
	 */
	[[nodiscard]] constexpr bool is_scope_name(const std::string_view name) noexcept
	{
		return name.find_first_of(",;\"\n") == std::string_view::npos;
	}

	/**
	 * @brief The id of `name`, assigned on first use; safe to call from multiple threads.
	 *
	 * @param name Scope name; TN_PROFILE_SCOPE passes a string literal.
	 * @return The id of `name`, the same on every thread.
	 *
	 * @warning Only the view of `name` is stored, so `name` must live until the program exits.
	 */
	[[nodiscard]] SiteId get_site_id(std::string_view name);

	/** @brief Totals of one scope on one thread, as written to one CSV row. */
	struct Row
	{
		std::size_t thread = 0;                // numbered by the profiler in order of first use
		std::string_view scope;                // the literal given to TN_PROFILE_SCOPE
		std::vector<std::string_view> parents; // scopes directly above this one, first seen first order
		std::int64_t count = 0; // number of timed runs (outermost only, so recursion counts only once)
		double total_s = 0.0;   // summed time of the timed runs
		double self_s = 0.0;    // time outside nested scopes, recursive runs included
		double mean_s = 0.0;    // mean time of a timed run
		double stddev_s = 0.0;  // standard deviation of the run times (Welford method)
	};

	/**
	 * @brief The rows of every thread; call it only while no other thread is recording.
	 *
	 * @return One row per scope and thread that ran it.
	 */
	[[nodiscard]] std::vector<Row> get_rows();

	/**
	 * @brief Writes `get_rows()` as CSV: `thread,scope,parents,count,total_s,self_s,mean_s,stddev_s`.
	 *
	 * @param out Stream the CSV is written to.
	 *
	 * `parents` lists the parent scopes separated by `;`. Call it only while no other thread is recording.
	 */
	void write_csv(std::ostream& out);

	/**
	 * @brief Sets the folder the profile is written to, and creates it now, so a bad path fails at startup.
	 *
	 * @param folder Folder for `profile_rank<rank>.csv`; a relative path starts from the working directory.
	 * @return false if the folder cannot be created or written to, or already has a profile; the previous
	 * folder is kept.
	 *
	 * Prints the folder's full path to stderr (rank 0 only; call set_rank first), or why it cannot be
	 * used. Without a call the folder is `<repo>/profiles/<start time in UTC>_<process id>`. Under MPI every
	 * rank must get the same folder. Call it from the main thread before any parallel work.
	 */
	[[nodiscard]] bool set_folder(std::string_view folder);

	/**
	 * @brief Sets the MPI rank, which names the file: `profile_rank<rank>.csv`.
	 *
	 * @param rank The MPI rank of this process; 0 if never called.
	 *
	 * Call it from the main thread before any parallel work.
	 */
	void set_rank(int rank);

	/** @brief Times one run of a scope, from construction to the end of the enclosing block. */
	class ScopeTimer
	{
	public:
		/**
		 * @brief Starts timing a run of `site` on the calling thread.
		 *
		 * @param site Scope being timed, from get_site_id.
		 */
		explicit ScopeTimer(SiteId site);

		/** @brief Stops timing, records the run on this thread and adds its time to the enclosing timer. */
		~ScopeTimer();

		ScopeTimer(const ScopeTimer&) = delete;
		ScopeTimer& operator=(const ScopeTimer&) = delete;
		ScopeTimer(ScopeTimer&&) = delete;
		ScopeTimer& operator=(ScopeTimer&&) = delete;

	private:
		SiteId site_;
		ScopeTimer* parent_;      // the timer directly enclosing this one on this thread, or nullptr
		Clock::time_point start_; // when this run began
		Seconds nested_{};        // time spent in directly nested timers
		bool outermost_ = false;  // false in a recursive run: its time stays with the outermost run
	};
}

// NOLINTBEGIN(cppcoreguidelines-macro-usage): token pasting has no non-macro equivalent
#define TN_CONCAT_IMPL(a, b) a##b
/**
 * @brief Pastes two tokens after expanding them, so `__LINE__` becomes a number.
 *
 * @param a First token; macros in it are expanded first.
 * @param b Second token; macros in it are expanded first.
 */
#define TN_CONCAT(a, b) TN_CONCAT_IMPL(a, b)
// NOLINTEND(cppcoreguidelines-macro-usage)

// Checked in both forms of the macro, so a bad name fails in every build.
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): `"" name` rejects anything but a literal
#define TN_CHECK_SCOPE_NAME(name)                                                                            \
	static_assert(::tn::profile::is_scope_name("" name), "a scope name cannot contain , ; \" or a newline")

#ifdef TN_PROFILE
// The id is looked up once per call site (static) and `"" name` rejects anything but a literal.
// NOLINTBEGIN(cppcoreguidelines-macro-usage): needs a per-call-site static and must vanish when off
/**
 * @brief Times the rest of the enclosing block under `name`.
 *
 * @param name Scope name, a string literal.
 *
 * Outside parallel regions it measures wall time; inside, each thread times its own runs. The block must
 * finish on the thread that started it: no scope may span a suspension point of an untied OpenMP task.
 * At most one use per source line.
 */
#define TN_PROFILE_SCOPE(name)                                                                               \
	TN_CHECK_SCOPE_NAME(name);                                                                               \
	static const ::tn::profile::SiteId TN_CONCAT(tn_profile_site_, __LINE__) =                               \
		::tn::profile::get_site_id("" name);                                                                 \
	const ::tn::profile::ScopeTimer TN_CONCAT(tn_profile_timer_, __LINE__)                                   \
	{                                                                                                        \
		TN_CONCAT(tn_profile_site_, __LINE__)                                                                \
	}
// NOLINTEND(cppcoreguidelines-macro-usage)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): must vanish when profiling is off
#define TN_PROFILE_SCOPE(name) TN_CHECK_SCOPE_NAME(name)
#endif
