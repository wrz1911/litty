#pragma once

#include <string>

namespace litty {

struct Options {
    std::string agency_socket;
};

// Run the terminal application until its window closes or the shell exits.
// Returns the process exit status for the shell (or 1 on startup failure).
int run(const Options &options);

} // namespace litty
