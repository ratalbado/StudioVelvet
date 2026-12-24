#include "editor/StudioApp.hpp"

int main() {
    lego::StudioApp app;
    if (!app.Init()) {
        return 1;
    }
    app.Run();
    app.Shutdown();
    return 0;
}