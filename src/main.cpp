#include <cstdio>
#include <string_view>

#include "app.hpp"

int main(int argc, char **argv) {
    litty::Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--agency") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "litty: --agency needs a socket path\n");
                return 2;
            }
            options.agency_socket = argv[++i];
        } else if (argument == "--agency-auto-allow") {
            if (i + 1 >= argc) {
                std::fprintf(stderr,
                             "litty: --agency-auto-allow needs a socket path\n");
                return 2;
            }
            options.agency_socket = argv[++i];
            options.agency_auto_allow = true;
        } else if (argument == "--help" || argument == "-h") {
            std::fprintf(stderr,
                         "usage: litty [--agency SOCKET | --agency-auto-allow SOCKET]\n"
                         "  --agency SOCKET            expose the LAP agent socket; each client\n"
                         "                             asks for runtime approval (Enter allow, Esc deny)\n"
                         "  --agency-auto-allow SOCKET expose the LAP agent socket with automatic\n"
                         "                             full authorization (development and testing)\n");
            return 0;
        } else {
            std::fprintf(stderr, "litty: unknown argument: %s\n",
                         argv[i]);
            return 2;
        }
    }
    return litty::run(options);
}
