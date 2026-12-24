#pragma once

#include "recompiler/cfg_analyzer.hpp"

#include <string>

namespace sh::recomp {

class CppEmitter {
public:
    static bool emit_unit(const std::string& unit_name,
                          size_t rom_size,
                          const CfgResult& cfg,
                          const std::string& out_cpp_path,
                          std::string& err);

    static bool emit_header(const std::string& out_hpp_path, std::string& err);
};

} // namespace sh::recomp
