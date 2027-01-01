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

#include "core/accounts.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/plugin_thread.h"
#include "core/plugins.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

std::string ReadFile(const std::string &path)
{
    std::string out;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        char buf[8192];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

void GlfwError(int code, const char *text)
{
    std::fprintf(stderr, "GLFW error %d: %s\n", code, text);
    core::LogLine("GLFW error %d: %s", code, text);
}

// How the application treats the outings of `account`: the type table they
// resolve with, whether their types are to be confirmed, where imported files
// go, and the plugin's own database.
core::InputSet::Source SourceOf(const core::Account &account, const std::string &support)
{
    core::InputSet::Source source;
    source.name = account.provider;
    source.types = account.provider == "garmindb" ? "garmin_connect" : account.provider;
    source.account = account.name;
    source.person = account.person;
    source.store = core::AccountStore(support, account);
    if (account.provider == "gpx") {
        source.confirm_types = true;
        source.import_dir = core::MemberOf(account.config, "dir");
        if (source.import_dir.empty())
            source.import_dir = support + (account.name == core::Account{}.name ? "/gpx" : "/gpx-" + account.name);
        core::MakeDirs(source.import_dir);
    }
    return source;
}

// The configuration `source`'s plugin is opened with: the account's, else for
// GarminDB the one in garmindb.json in the user folder ({"base_dir": "..."}),
// else the plugin's defaults (~/HealthData); and the store.
std::string SourceConfig(const core::Account &account, const core::InputSet::Source &source)
{
    std::string config = account.config;
    if (config.empty() && account.provider == "garmindb")
        config = ReadFile(core::UserSupportDir() + "/garmindb.json");
    if (!source.import_dir.empty())
        config = core::WithMember(config, "dir", source.import_dir);
    return core::WithMember(config, "store", source.store);
}

// Plugins found on disk become the controllers' services.
void ConnectServices(app::AppController &ctl, app::MapViewController &map, app::Intents &out)
{
    const std::vector<std::string> roots = {core::BundledPluginsDir(), core::UserPluginsDir()};
    const std::string share = core::BundledShareDir();
    ctl.LoadTypes(ReadFile(share + "/types/labels.json"), "garmin_connect",
                   ReadFile(share + "/types/garmin_connect.json"));
    // GPX files: Garmin Connect's own exports use its type keys; other
    // applications' names on top.
    ctl.LoadTypeSource("gpx", ReadFile(share + "/types/garmin_connect.json"));
    ctl.LoadTypeSource("gpx", ReadFile(share + "/types/gpx.json"));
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
    // Every input source, GarminDB first (it wins over duplicates): one
    // account each, or those the user lists in accounts.json.
    const std::string support = core::UserSupportDir();
    ctl.SetLibraryFile(support + "/library.sqlite");
    std::vector<core::LoadedPlugin> ordered = inputs.loaded;
    std::stable_sort(ordered.begin(), ordered.end(), [](const core::LoadedPlugin &a, const core::LoadedPlugin &b) {
        return std::string(a.info->name) == "garmindb" && std::string(b.info->name) != "garmindb";
    });
    std::vector<std::string> providers, problems;
    for (const core::LoadedPlugin &p : ordered)
        providers.push_back(p.info->name);
    bool opened = false;
    for (const core::Account &account : core::AccountsOf(ReadFile(support + "/accounts.json"), providers, problems)) {
        const core::LoadedPlugin &p =
            ordered[static_cast<size_t>(std::find(providers.begin(), providers.end(), account.provider) - providers.begin())];
        core::InputSet::Source source = SourceOf(account, support);
        source.vtable = static_cast<const or_input_vtable *>(p.info->vtable);
        const std::string config = SourceConfig(account, source);
        char err[512] = "";
        core::CallPlugin(source.vtable, [&] { source.handle = source.vtable->open(config.c_str(), err, sizeof err); });
        if (!source.handle) {
            out.PushText(app::IntentKind::ReportError, "Cannot open " + account.provider + ": " + err);
            continue;
        }
        core::LogLine("input plugin %s %s (%s), account %s", p.info->name, p.info->version, p.path.c_str(),
                      account.name.c_str());
        ctl.AddInput(source);
        opened = true;
    }
    for (const std::string &p : problems)
        out.PushText(app::IntentKind::ReportError, "accounts.json: " + p);
    if (inputs.loaded.empty())
        out.PushText(app::IntentKind::ReportError, "No input plugin found in " + roots[0] + "/input");
    if (opened)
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
