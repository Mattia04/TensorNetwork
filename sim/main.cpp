// Entry point: runs the simulations.

#include <cstddef>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>

#include "tn/build_info.hpp"
#include "tn/profile.hpp"

int main(const int argc, char** argv)
{
	// span gives bounds-safe access to argv.
	const std::span args(argv, static_cast<std::size_t>(argc));

	// argc can be 0, and subspan(1) of an empty span is undefined behaviour.
	const auto options = args.empty() ? args : args.subspan(1);

	std::optional<std::string_view> profile_folder;
	bool folder_next = false; // if the previous option was --profile-out, this one is its folder

	for (const std::string_view arg : options)
	{
		if (folder_next)
		{
			if (arg.starts_with('-'))
			{
				break; // an option, so the folder is missing: reported after the loop
			}
			profile_folder = arg;
			folder_next = false;
			continue;
		}

		if (arg == "--help" || arg == "-h")
		{
			std::cout
			    << "Usage: tn [option]\n"
			       "\n"
			       "Options:\n"
			       "  -h, --help            print this help and exit\n"
			       "  -v, --version         print the build mode and whether profiling is on, then exit\n"
			       "  --profile-out <dir>   write the profile to <dir> instead of profiles/\n";
			return 0; // a --help query should not do anything else
		}

		if (arg == "--version" || arg == "-v")
		{
			std::cout << "build mode: " << tn::build_mode_name() << "\n"
			          << "profiling: " << (tn::profiling_enabled ? "on" : "off") << "\n";
			return 0; // a --version query should not do anything else
		}

		if (arg == "--profile-out")
		{
			folder_next = true;
			continue;
		}

		std::cerr << "Unknown option: " << arg << "\n";
		return 1; // return error if unknown option
	}

	if (folder_next)
	{
		std::cerr << "--profile-out requires a folder\n";
		return 1;
	}

	if (profile_folder.has_value())
	{
		if constexpr (!tn::profiling_enabled)
		{
			std::cerr << "profiling is off: --profile-out ignored\n";
		}
		// Checked now, before the simulation runs, so a bad path does not lose the profile at exit.
		else if (!tn::profile::set_folder(*profile_folder))
		{
			return 1;
		}
	}

	return 0;
}
