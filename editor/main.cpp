#include "editor/StudioApp.hpp"

// LegoStudio [project folder or project.lego.json]
int main(int argc, char** argv) {
    lego::StudioApp app;
    if (!app.Init(argc > 1 ? argv[1] : "")) {
        return 1;
    }
    app.Run();
    app.Shutdown();
    return 0;
}