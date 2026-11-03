#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

// HLSL to DXIL or SPIR-V through DXC's library (dxcompiler.dll, the compiler the engine's own
// shaders are built with; NCSA license, a build tool only, never shipped with a game).
namespace shader_tool {

struct CompileRequest {
    std::string file;                 // the HLSL file, absolute
    std::string entry = "main";
    std::string profile;              // vs_6_0, ps_6_0, cs_6_0
    bool spirv = false;
    std::vector<std::string> include_dirs;
    std::vector<std::string> extra_arguments;  // passed as they are
};

struct CompileResult {
    bool ok = false;
    std::vector<std::uint8_t> code;
    std::string messages;          // errors and warnings, as DXC prints them
    std::set<std::string> files;   // every file read: the source and what it included
};

class DxcCompiler {
public:
    // Loads DXC (dxcompiler.dll, and dxil.dll if it is there) from `folder`, or from the program's
    // folder when it is empty; IsReady is false and `error` says why when it cannot.
    DxcCompiler(const std::string& folder, std::string& error);
    ~DxcCompiler();
    DxcCompiler(const DxcCompiler&) = delete;
    DxcCompiler& operator=(const DxcCompiler&) = delete;

    // False when dxcompiler.dll could not be started.
    bool IsReady() const;
    CompileResult Compile(const CompileRequest& request);

private:
    struct Impl;
    Impl* impl_;
};

} // namespace shader_tool
