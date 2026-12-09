// kartframe-mods: the Mods page's helper (mods_tool.h says what it does), and art-title, the library art's logo
// (art_title.h), which art.py runs at install.
#include "mods_tool.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#if KF_HAVE_ART_TITLE
#include "art_title.h"
#endif

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "art-title") == 0) {
#if KF_HAVE_ART_TITLE
        return kf::art::Main(std::vector<std::string>(argv + 2, argv + argc));
#else
        std::cerr << "art-title: this kartframe-mods was built without libpng" << std::endl;
        return 1;
#endif
    }
    return kf::modstool::Main(argc, argv);
}
