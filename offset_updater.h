// language: C++20, file: offset_updater.h, target: Windows 10/11 x64, MSVC
#pragma once

#include <string>

namespace OffsetUpdater {

    struct Result {
        bool success = false;
        int build_number = 0;
        std::string message;
    };

    Result UpdateAndApply(const std::string& output_path);

} // namespace OffsetUpdater#pragma once
