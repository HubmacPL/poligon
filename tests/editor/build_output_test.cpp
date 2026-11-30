// What a build wrote, read as data (engine/src/editor/build_runner.h), and the names of scripts' files.
#include <cstdio>

#include "build_runner.h"
#include "script_template.h"
#include "test_support.h"

int main() {
    using test::Expect;
    const std::vector<poligon::BuildMessage> messages = poligon::ParseBuildOutput(
        "[1/3] Building CXX object CMakeFiles\\a.dir\\src\\a.cpp.obj\n"
        "FAILED: CMakeFiles/a.dir/src/a.cpp.obj\n"
        "C:\\PROGRA~2\\cl.exe /nologo /TP -Dx(1) : error-prone -c C:\\game\\src\\a.cpp\n"
        "C:\\game\\src\\a.cpp(12): error C2065: 'x': undeclared identifier\n"
        "C:\\game\\src\\a.cpp(12): error C2065: 'x': undeclared identifier\n"
        "C:\\game (new)\\src\\a.cpp(13,7): warning C4189: 'y': local variable\n"
        "C:\\game\\src\\a.cpp(1): fatal error C1083: Cannot open include file: 'nothing.h'\n"
        "a.cpp.obj : error LNK2019: unresolved external symbol \"int __cdecl f(void)\" (?f@@YAHXZ)\n"
        "LINK : fatal error LNK1168: cannot open game.dll for writing\n"
        "C:/game/shaders/leaf.material.hlsl:8:15: error: use of undeclared identifier 'z'\n"
        "CMake Error at CMakeLists.txt:24 (no_such_command):\n"
        "  Unknown CMake command\n"
        "  \"no_such_command\".\n"
        "\n"
        "CMake Error: could not find anything\n"
        "ninja: build stopped: subcommand failed.\n",
        "C:\\game");
    for (const poligon::BuildMessage& message : messages) {
        std::printf("  %s %s:%d:%d %s %s\n", message.is_error ? "error" : "warning", message.file.c_str(), message.line, message.column, message.code.c_str(), message.text.c_str());
    }
    Expect(messages.size() == 8, "eight messages, the one written twice once");
    if (messages.size() == 8) {
        Expect(messages[0].is_error && messages[0].file == "C:\\game\\src\\a.cpp" && messages[0].line == 12 && messages[0].code == "C2065" && messages[0].text == "'x': undeclared identifier",
               "the compiler's");
        Expect(!messages[1].is_error && messages[1].file == "C:\\game (new)\\src\\a.cpp" && messages[1].line == 13 && messages[1].column == 7, "a warning, in a folder with parentheses");
        Expect(messages[2].code == "C1083" && messages[2].line == 1 && messages[2].is_error, "a fatal error");
        Expect(messages[3].code == "LNK2019" && messages[3].file.empty() && messages[3].text.find("a.cpp.obj: unresolved") == 0, "the linker's");
        Expect(messages[4].code == "LNK1168", "a fatal one of the linker's");
        Expect(messages[5].code == "shader" && messages[5].line == 8 && messages[5].column == 15 && messages[5].text == "use of undeclared identifier 'z'", "the shader compiler's");
        Expect(messages[6].code == "CMake" && messages[6].line == 24 && messages[6].text == "Unknown CMake command \"no_such_command\".", "CMake's, over lines");
        Expect(messages[7].code == "CMake" && messages[7].line == 0, "CMake's without a place");
    }
    Expect(poligon::ScriptFileName("BlackBear") == "black_bear" && poligon::ScriptFileName("AIDriver") == "ai_driver" && poligon::ScriptFileName("Door2") == "door2",
           "a script's file name");
    return test::ExitCode();
}
