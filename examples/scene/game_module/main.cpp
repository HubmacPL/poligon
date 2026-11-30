// The game's own program: its module linked in.
// Usage: example_game_module --headless --ticks 120
#include "poligon/scene/game_module.h"

extern "C" const poligon::GameModule* PoligonGetGameModule();

int main(int argc, char** argv) {
    return poligon::RunGameModule(*PoligonGetGameModule(), argc, argv);
}
