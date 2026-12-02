// A test program that hits abort() or a flecs assertion ends at once with a report (test_support.h installs
// the crash handler before main), instead of the debug C runtime's dialog box that left a test waiting until
// CTest's timeout. CTest requires the report and gives it 30 seconds.
// Usage: test_abort_test abort|flecs
#include <cstdlib>
#include <cstring>

#include "poligon/ecs/ecs.h"
#include "test_support.h"

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "abort") == 0) {
        std::abort();
    }
    if (argc == 2 && std::strcmp(argv[1], "flecs") == 0) {
        flecs::world world;
        flecs::entity gone = world.entity();
        gone.destruct();
        gone.set<flecs::Component>({});  // an entity that is not alive any more: flecs asserts and aborts
    }
    return test::ExitCode();
}
