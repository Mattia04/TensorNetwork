// Entry point: runs the simulations.

#include <cstddef>
#include <iostream>
#include <span>
#include <string_view>

#include "tn/build_info.hpp"

int main(const int argc, char** argv)
{
	{
		// span gives bounds-safe access to argv.
		const std::span args(argv, static_cast<std::size_t>(argc));

		// Skip argv[0] (program name); if argc == 0 there is none, so avoid undefined behavior with args-subspan(1).
		const auto options = args.empty() ? args : args.subspan(1);

		for (const std::string_view arg : options)
		{
			if (arg == "--help" || arg == "-h")
			{
				std::cout << "Usage: tn [option]\n"
							 "\n"
							 "Options:\n"
							 "  -h, --help     print this help and exit\n"
							 "  -v, --version  print the build mode and whether profiling is on, then exit\n";
				return 0; // a --help query should not do anything else
			}

			if (arg == "--version" || arg == "-v")
			{
				std::cout << "build mode: " << tn::build_mode_name() << "\n"
				          << "profiling: " << (tn::profiling_enabled ? "on" : "off") << "\n";
				return 0; // a --version query should not do anything else
			}

			std::cerr << "Unknown option: " << arg << "\n";
			return 1; // return error if unknown option
		}
	}

	return 0;
}
