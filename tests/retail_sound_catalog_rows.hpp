#pragma once

#include <map>
#include <sstream>
#include <string>

namespace btb::test {

// The retail SoundManager (0x00402B85) assigns sound IDs by binklist row, not
// by the number each row lists. Tests that name sparse IDs ("x.wav 510") are
// expanded into rows so each file lands at the row of its listed ID.
inline std::string positional_catalog(const std::string& listed) {
    std::map<int, std::string> by_id;
    std::istringstream in(listed);
    std::string name;
    int id = 0;
    while (in >> name >> id) by_id[id] = name;
    std::string text;
    const int rows = by_id.empty() ? 0 : by_id.rbegin()->first + 1;
    for (int i = 0; i < rows; ++i) {
        const auto it = by_id.find(i);
        text += (it != by_id.end() ? it->second : "FILL_" + std::to_string(i) + ".wav") +
                " " + std::to_string(i) + "\n";
    }
    return text;
}

}  // namespace btb::test
