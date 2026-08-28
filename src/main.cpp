#include "App.hpp"

// Thin bootstrap (CANON). Everything real is in App / Shell / the core.
int main(int argc, char** argv) {
    return quire::App::create()->run(argc, argv);
}
