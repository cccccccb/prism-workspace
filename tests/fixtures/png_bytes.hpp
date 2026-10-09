#pragma once
#include <string>

namespace module_test {
inline std::string PngBytes()
{
    // Same bytes as checker.png; embedded only in test fixtures.
    static constexpr unsigned char bytes[]{
        137, 80,  78,  71,  13, 10,  26, 10,  0,   0,   0,   13,  73,  72,  68,  82,  0,
        0,   0,   4,   0,   0,  0,   4,  8,   6,   0,   0,   0,   169, 241, 158, 126, 0,
        0,   0,   26,  73,  68, 65,  84, 120, 156, 99,  248, 207, 192, 240, 159, 97,  203,
        255, 255, 48,  154, 1,  153, 3,  166, 9,   170, 0,   0,   238, 96,  37,  129, 93,
        153, 34,  172, 0,   0,  0,   0,  73,  69,  78,  68,  174, 66,  96,  130,
    };
    return {reinterpret_cast<const char *>(bytes), sizeof(bytes)};
}
} // namespace module_test
