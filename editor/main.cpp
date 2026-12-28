#include "editor/StudioApp.hpp"

// StudioVelvet [project folder or project.velvet.json]
int main(int argc, char** argv) {
    velvet::StudioApp app;
    if (!app.Init(argc > 1 ? argv[1] : "")) {
        return 1;
    }
    app.Run();
    app.Shutdown();
    return 0;
}