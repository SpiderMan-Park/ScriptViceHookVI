// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace shvi::plugins {
// Single source for manifest admission and runtime queries. A 2D submission
// API cannot stand in for the post-overlay Direct3D callback required by 1.4.
inline std::vector<std::string> Capabilities(const char* host,bool integrated,bool adapter,
                                              bool child,bool natives,bool graphics) {
    std::vector<std::string> caps{"script_tick","diagnostics","claims","messages"};
    caps.emplace_back(std::string("host.")+host);
    if(integrated && !child && !adapter)caps.emplace_back("host.integrated");
    if(natives)caps.emplace_back("natives");
    if(integrated && !child && !adapter && natives && graphics)
        caps.emplace_back("shvi.vise.runtime");
    if(!adapter){
        caps.emplace_back("keyboard");
        caps.emplace_back("entities");
        if(graphics){
            caps.emplace_back("canvas");
            caps.emplace_back(child?"vice.canvas":"present");
        }
    }
    return caps;
}
} // namespace shvi::plugins
