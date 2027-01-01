#include "app/app_controller.h"

#include "app/reports.h"

namespace app {

AppController::AppController(AppModel &model)
    : model_(model), accounts_(model, input_), library_(model, input_), query_(model), outing_(model, input_), segments_(model, input_),
      comparison_(model, input_), session_(model),
      // Tick order: accounts first, their sync has outings read again; outings and tracks first, then what depends on them.
      domains_{&accounts_, &library_, &query_, &outing_, &segments_, &comparison_, &session_}
{
}

AppController::~AppController() { Shutdown(); }

void AppController::LoadTypes(const std::string &labels_json, const std::string &source, const std::string &source_json)
{
    if (labels_json.empty() || source_json.empty()) {
        ReportError(model_, "Cannot read the activity type tables");
        return;
    }
    openrider::sdk::Status status = model_.types.LoadLabels(labels_json);
    if (!status.Ok())
        ReportError(model_, status.error);
    status = model_.types.LoadSource(source, source_json);
    if (!status.Ok())
        ReportError(model_, status.error);
}

void AppController::AddInput(const or_input_vtable *input, void *handle, std::string name, std::string types,
                             bool confirm_types, std::string import_dir)
{
    core::InputSet::Source source;
    source.vtable = input;
    source.handle = handle;
    source.name = std::move(name);
    source.types = std::move(types);
    source.confirm_types = confirm_types;
    source.import_dir = std::move(import_dir);
    AddInput(std::move(source));
}

void AppController::AddInput(core::InputSet::Source source)
{
    accounts_.Add(std::move(source));
}

void AppController::AddProvider(const std::string &name, const or_input_vtable *vtable)
{
    accounts_.AddProvider(name, vtable);
}

void AppController::OpenAccounts(const std::string &support) { accounts_.Open(support); }

void AppController::SetLibraryFile(const std::string &path)
{
    if (const openrider::sdk::Status opened = input_.Index().Open(path); !opened.Ok())
        ReportError(model_, "Library: " + opened.error);
}

void AppController::LoadTypeSource(const std::string &source, const std::string &source_json)
{
    const openrider::sdk::Status status = model_.types.LoadSource(source, source_json);
    if (!status.Ok())
        ReportError(model_, status.error);
}

void AppController::SetOutingTypesFile(const std::string &path) { library_.SetTypesFile(path); }

void AppController::AddFilter(const or_filter_vtable *filter) { outing_.AddFilter(filter); }

void AppController::AddSegmentMethod(const or_segments_vtable *method) { segments_.AddMethod(method); }

void AppController::Start()
{
    library_.Start();
    accounts_.Sync(false);
}

void AppController::CloseInputs() { input_.Set().CloseAll(); }

void AppController::Tick(Intents &out)
{
    for (ModelDomain *domain : domains_)
        domain->Tick(out);
}

void AppController::Handle(const Intent &intent, Intents &out)
{
    if (intent.kind == IntentKind::ReopenAccounts) {
        Shutdown();
        library_.Reset();
        accounts_.Reopen();
        Start();
        return;
    }
    for (ModelDomain *domain : domains_)
        if (domain->Handles(intent.kind)) {
            domain->Handle(intent, out);
            return;
        }
}

void AppController::Shutdown()
{
    // Segment builds first (they read tracks), then the readers of the input.
    segments_.Shutdown();
    for (ModelDomain *domain : domains_)
        domain->Shutdown();
}

} // namespace app
