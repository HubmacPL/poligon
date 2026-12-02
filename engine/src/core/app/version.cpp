#include "poligon/core/version.h"

// The numbers come from project() in CMakeLists.txt (engine/src/core/CMakeLists.txt).
namespace poligon {

Version GetEngineVersion() {
    return Version{POLIGON_VERSION_MAJOR, POLIGON_VERSION_MINOR, POLIGON_VERSION_PATCH};
}

const char* GetEngineVersionString() {
    return POLIGON_VERSION_TEXT;
}

} // namespace poligon
