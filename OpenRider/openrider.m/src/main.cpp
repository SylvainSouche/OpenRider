// OpenRider -- entry point. Wires the MVC together:
//   model        app::AppModel, changed only by app::AppController
//   view models  owned by their view controllers (main, list, map, outing)
//   views        ui::draw_* -- read-only, report intents
// Each frame: views draw and push intents; then app::step() runs the
// background ticks and routes every intent to its controller.

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>
#include <GLFW/glfw3.h>

#include "views.h"

#include "core/account_file.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/plugins.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void GlfwError(int code, const char *text)
{
    std::fprintf(stderr, "GLFW error %d: %s\n", code, text);
    core::LogLine("GLFW error %d: %s", code, text);
}

// Plugins found on disk become the controllers' services.
void ConnectServices(app::AppController &ctl, app::MapViewController &map, app::Intents &out)
{
    const std::vector<std::string> roots = {core::BundledPluginsDir(), core::UserPluginsDir()};
    const std::string share = core::BundledShareDir();
    ctl.LoadTypes(core::ReadTextFile(share + "/types/labels.json"), "garmin_connect",
                   core::ReadTextFile(share + "/types/garmin_connect.json"));
    // GPX files: Garmin Connect's own exports use its type keys; other
    // applications' names on top.
    ctl.LoadTypeSource("gpx", core::ReadTextFile(share + "/types/garmin_connect.json"));
    ctl.LoadTypeSource("gpx", core::ReadTextFile(share + "/types/gpx.json"));
    ctl.SetOutingTypesFile(core::UserSupportDir() + "/outing_types.json");

    const core::PluginScan filters = core::LoadPlugins(roots, OR_PLUGIN_FILTER);
    for (const core::LoadedPlugin &p : filters.loaded) {
        ctl.AddFilter(static_cast<const or_filter_vtable *>(p.info->vtable));
        core::LogLine("filter plugin %s (%s)", p.info->name, p.path.c_str());
    }
    const core::PluginScan segment_methods = core::LoadPlugins(roots, OR_PLUGIN_SEGMENTS);
    for (const core::LoadedPlugin &p : segment_methods.loaded) {
        ctl.AddSegmentMethod(static_cast<const or_segments_vtable *>(p.info->vtable));
        core::LogLine("segments plugin %s (%s)", p.info->name, p.path.c_str());
    }
    for (const std::string &p : segment_methods.problems)
        out.PushText(app::IntentKind::ReportError, "Plugin refused: " + p);
    const core::PluginScan inputs = core::LoadPlugins(roots, OR_PLUGIN_INPUT);
    for (const std::string &p : filters.problems)
        out.PushText(app::IntentKind::ReportError, "Plugin refused: " + p);
    for (const std::string &p : inputs.problems)
        out.PushText(app::IntentKind::ReportError, "Plugin refused: " + p);
    const std::string support = core::UserSupportDir();
    ctl.SetLibraryFile(support + "/library.sqlite");
    for (const core::LoadedPlugin &p : inputs.loaded) {
        ctl.AddProvider(p.info->name, static_cast<const or_input_vtable *>(p.info->vtable));
        core::LogLine("input plugin %s %s (%s)", p.info->name, p.info->version, p.path.c_str());
    }
    if (inputs.loaded.empty())
        out.PushText(app::IntentKind::ReportError, "No input plugin found in " + roots[0] + "/input");
    ctl.OpenAccounts(support);
    ctl.Start();
    // Coordinate systems: those shipped, then the user's own (optional).
    for (const std::string &p : map.LoadCrs(share + "/crs.txt"))
        out.PushText(app::IntentKind::ReportError, "Coordinate systems: " + p);
    const std::string user_crs = core::UserSupportDir() + "/crs.txt";
    if (FILE *file = std::fopen(user_crs.c_str(), "r")) {
        std::fclose(file);
        for (const std::string &p : map.LoadCrs(user_crs))
            out.PushText(app::IntentKind::ReportError, "Coordinate systems: " + p);
    }
    for (const std::string &p : map.LoadLayers({share + "/layers", core::UserSupportDir() + "/layers"}, roots,
                                                core::UserCacheDir() + "/tiles", "opentopomap"))
        out.PushText(app::IntentKind::ReportError, p);
}

} // namespace

// @impl 0f87-6acd-23b0-c555
int main(int argc, char **argv)
{
    // --frames N: draw N frames, then quit as when the window is closed, and
    // say so on stdout -- the GUI smoke test (gui.tst), run unattended.
    long frames_left = -1;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames_left = std::strtol(argv[++i], nullptr, 10);
        } else {
            std::fprintf(stderr, "usage: openrider [--frames N]\n");
            return 2;
        }
    }
    const long frames_asked = frames_left;

    core::LogOpenSession(core::UserLogsDir());
    core::LogLine("OpenRider starting");

    glfwSetErrorCallback(GlfwError);
    if (!glfwInit())
        return 1;
    // OpenGL 3.2 core: the highest common denominator macOS still offers.
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    GLFWwindow *window = glfwCreateWindow(1280, 800, "OpenRider", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ui::ApplyTheme();
    ui::LoadFonts(core::BundledShareDir() + "/fonts/Phosphor.ttf");
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    {
        app::AppModel model;
        app::AppController app_ctl(model);
        app::MainViewController main_vc;
        app::ListViewController list_vc;
        app::MapViewController map_vc;
        app::OutingViewController outing_vc;
        app::ComparisonViewController comparison_vc;
        app::Controllers controllers{model, app_ctl, main_vc, list_vc, map_vc, outing_vc, comparison_vc};
        app::Intents intents;
        ConnectServices(app_ctl, map_vc, intents);
        ui::TextureMirror textures;

        while (!glfwWindowShouldClose(window) && !model.quit && frames_left != 0) {
            if (frames_left > 0)
                --frames_left;
            glfwPollEvents();
            app::Step(controllers, intents);

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            const ui::ViewModels view_models{main_vc.ViewModel(), list_vc.ViewModel(), map_vc.ViewModel(),
                                             outing_vc.ViewModel(), comparison_vc.ViewModel()};
            ui::DrawMainView(model, view_models, textures, intents);
            ImGui::Render();

            int w, h;
            glfwGetFramebufferSize(window, &w, &h);
            glViewport(0, 0, w, h);
            glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(window);
        }

        // Background work stops before the services it uses go away.
        app_ctl.Shutdown();
        map_vc.Shutdown();
        app_ctl.CloseInputs();
        core::LogLine("OpenRider exiting");
        if (frames_asked >= 0)
            std::printf("openrider: %ld frames drawn, OpenGL %s on %s\n", frames_asked - frames_left,
                        reinterpret_cast<const char *>(glGetString(GL_VERSION)),
                        reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
