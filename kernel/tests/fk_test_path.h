#pragma once

#include <cstdio>
#include <random>
#include <string>

namespace fktest {

// File temporaneo diverso per ogni chiamata: i casi della suite girano anche
// in processi paralleli e con un nome fisso si cancellavano a vicenda.
inline std::string temporaryPath(const std::string &name) {
    std::random_device source;
    return std::string(P_tmpdir) + "/" + std::to_string(source()) + std::to_string(source()) + "_" + name;
}

}
