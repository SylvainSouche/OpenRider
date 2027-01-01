#include "app/library_domain.h"

#include "app/library_refresh.h"
#include "app/reports.h"

#include "core/file_import.h"
#include "core/log.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>

namespace app {

void LibraryDomain::Start()
{
    if (!input_.Ready())
        return;
    library_.StartScan(&input_.Set(), &model_.types, &input_.Index());
    model_.scanning = true;
    core::LogLine("scanning %s", model_.input_name.c_str());
}

void LibraryDomain::Reset()
{
    model_.outings.clear();
    ++model_.outings_version;
    model_.tracks.clear();
    model_.segment_groups.clear();
    model_.comparison.open = false;
    model_.comparison.runs.clear();
    ++model_.comparison.runs_version;
    model_.selected = -1;
    model_.points_id.clear();
    model_.importing = -1;
    model_.import_queue.clear();
    model_.status.clear();
    std::vector<core::Outing> dropped;
    library_.Take(dropped);
    fresh_.clear();
    hidden_ids_.clear();
    refreshing_ = refresh_wanted_ = scan_reported_ = false;
    scan_error_.clear();
}

void LibraryDomain::SetTypesFile(const std::string &path)
{
    const openrider::sdk::Status loaded = types_.Load(path);
    if (!loaded.Ok())
        ReportError(model_, "Outing types: " + loaded.error);
}

bool LibraryDomain::Handles(IntentKind kind) const
{
    return kind == IntentKind::ReloadOverview || kind == IntentKind::SetOutingType ||
           kind == IntentKind::ConfirmOutingTypes || kind == IntentKind::ImportFiles ||
           kind == IntentKind::ImportAccept || kind == IntentKind::ImportCancel ||
           kind == IntentKind::RescanLibrary;
}

void LibraryDomain::Handle(const Intent &intent, Intents &)
{
    switch (intent.kind) {
    case IntentKind::ReloadOverview:
        if (scan_reported_)
            LoadOverview(true);
        break;
    case IntentKind::RescanLibrary:
        refresh_wanted_ = true;
        break;
    case IntentKind::SetOutingType:
        if (intent.i >= 0 && intent.i < static_cast<int>(model_.outings.size()) && !intent.text.empty()) {
            core::Outing &outing = model_.outings[static_cast<size_t>(intent.i)];
            outing.type = core::TypeOfKey(intent.text);
            ++model_.outings_version;  // groups by sport change
            if (outing.confirmed)      // a settled outing changed: remembered at once
                RememberType(outing);
        }
        break;
    case IntentKind::ConfirmOutingTypes: {
        size_t settled = 0;
        for (size_t i = 0; i < model_.outings.size(); ++i) {
            core::Outing &outing = model_.outings[i];
            if (!outing.confirmed && static_cast<int>(i) != model_.importing) {  // the import is asked apart
                outing.confirmed = true;
                RememberType(outing);
                ++settled;
            }
        }
        if (settled > 0) {
            ++model_.outings_version;
            core::LogLine("%zu outing types confirmed", settled);
        }
        break;
    }
    case IntentKind::ImportFiles:
        model_.import_queue.insert(model_.import_queue.end(), intent.ids.begin(), intent.ids.end());
        NextImport();
        break;
    case IntentKind::ImportAccept:
        if (model_.importing >= 0 && model_.importing < static_cast<int>(model_.outings.size())) {
            core::Outing &outing = model_.outings[static_cast<size_t>(model_.importing)];
            outing.confirmed = true;
            RememberType(outing);
            core::LogLine("imported %s as %s (%s)", model_.importing_file.c_str(), outing.raw.id, outing.type.Key().c_str());
            imported_ = true;
            ++model_.outings_version;
        }
        model_.importing = -1;
        NextImport();
        break;
    case IntentKind::ImportCancel:
        if (model_.importing >= 0 && model_.importing < static_cast<int>(model_.outings.size())) {
            std::remove(import_copy_.c_str());
            const core::Outing &dropped = model_.outings[static_cast<size_t>(model_.importing)];
            const openrider::sdk::Status forgotten = input_.Index().Forget(
                input_.Set().Sources()[dropped.source], input_.Set().NativeId(dropped.raw.id));
            if (!forgotten.Ok())
                ReportError(model_, "Library: " + forgotten.error);
            model_.outings.erase(model_.outings.begin() + model_.importing);
            if (model_.selected >= model_.importing)
                model_.selected = model_.selected == model_.importing ? -1 : model_.selected - 1;
            ++model_.outings_version;
            core::LogLine("import of %s cancelled", model_.importing_file.c_str());
        }
        model_.importing = -1;
        NextImport();
        break;
    default:
        break;
    }
}

void LibraryDomain::RememberType(core::Outing &outing)
{
    edited_ = true;
    const core::InputSet &inputs = input_.Set();
    if (inputs.CanEdit(outing.source)) {
        openrider::sdk::Status kept = inputs.SetEdit(outing.raw.id, OR_ATTRIBUTE_TYPE, outing.type.Key().c_str());
        if (kept.Ok()) {
            outing.type_edited = true;
            kept = input_.Index().SetType(inputs.Sources()[outing.source], inputs.NativeId(outing.raw.id), outing.type);
            if (!kept.Ok())
                ReportError(model_, "Library: " + kept.error);
            return;
        }
        ReportError(model_, "Outing types: " + kept.error);  // then the file, rather than lose it
    }
    types_.Set(outing.raw.id, outing.type);
    if (const openrider::sdk::Status saved = types_.Save(); !saved.Ok())
        ReportError(model_, "Outing types: " + saved.error);
}

void LibraryDomain::NextImport()
{
    if (refreshing_)
        return;  // once it has ended
    core::InputSet &inputs = input_.Set();
    size_t target = inputs.Sources().size();
    for (size_t s = 0; s < inputs.Sources().size() && target == inputs.Sources().size(); ++s)
        if (!inputs.Sources()[s].import_dir.empty())
            target = s;
    while (model_.importing < 0 && !model_.import_queue.empty()) {
        const std::string file = model_.import_queue.front();
        model_.import_queue.erase(model_.import_queue.begin());
        if (target == inputs.Sources().size()) {
            ReportError(model_, "No source takes imported files");
            model_.import_queue.clear();
            break;
        }
        std::string error;
        const std::string copy = core::CopyIntoFolder(file, inputs.Sources()[target].import_dir, error);
        if (copy.empty()) {
            ReportError(model_, "Import: " + error);
            continue;
        }
        // The source read again: the new outing is the one not known yet;
        // duplicates of the other sources' outings are left out.
        std::set<std::string> known;
        std::vector<or_outing> others;
        for (const core::Outing &outing : model_.outings) {
            known.insert(outing.raw.id);
            if (outing.source != target && inputs.Sources()[outing.source].person == inputs.Sources()[target].person)
                others.push_back(outing.raw);
        }
        const core::SourceScan scan = core::ScanSource(inputs, model_.types, target, others);
        const core::Outing *fresh = nullptr;
        for (const core::Outing &outing : scan.outings)
            if (!known.count(outing.raw.id))
                fresh = &outing;
        const std::string name = std::filesystem::path(file).filename().string();
        if (!fresh) {
            const bool duplicate = std::any_of(scan.duplicates.begin(), scan.duplicates.end(), [&](const core::DuplicateOuting &d) {
                return !hidden_ids_.count(d.outing.raw.id);
            });
            std::remove(copy.c_str());
            ReportError(model_, name + (duplicate ? ": this outing is already in the library, not imported"
                                                  : ": no track in this file, not imported"));
            continue;
        }
        core::Outing outing = *fresh;
        if (const openrider::sdk::Status stored = input_.Index().Replace(inputs, target, scan); !stored.Ok())
            ReportError(model_, "Library: " + stored.error);
        if (!outing.type_edited && types_.Find(outing.raw.id, outing.type))
            outing.confirmed = true;
        model_.outings.push_back(outing);
        ++model_.outings_version;
        model_.importing = static_cast<int>(model_.outings.size()) - 1;
        model_.importing_file = file;
        import_copy_ = copy;
    }
    if (model_.importing < 0 && model_.import_queue.empty() && imported_) {
        imported_ = false;
        LoadOverview(false);
    }
}

void LibraryDomain::LoadOverview(bool all)
{
    overview_.Stop();
    overview_.Take(model_.tracks);
    if (all)
        model_.tracks.clear();
    tracks_reported_ = false;
    std::set<std::string> known, loaded;
    for (const core::Outing &outing : model_.outings)
        known.insert(outing.raw.id);
    auto &tracks = model_.tracks;
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [&](const auto &track) { return !known.count(track.id); }),
                 tracks.end());
    for (const auto &track : tracks)
        loaded.insert(track.id);
    std::vector<std::string> ids;
    for (const core::Outing &outing : model_.outings)
        if (!loaded.count(outing.raw.id))
            ids.push_back(outing.raw.id);
    overview_.Start(&input_.Set(), ids, model_.EnabledFilters());
}

void LibraryDomain::SettleTypes(std::vector<core::Outing> &outings)
{
    std::map<std::string, const core::Outing *> edited;  // duplicates left out, by the outing shown
    const std::vector<core::DuplicateOuting> duplicates = library_.Duplicates();
    for (const core::DuplicateOuting &duplicate : duplicates)
        if (duplicate.outing.type_edited)
            edited.emplace(duplicate.kept, &duplicate.outing);
    for (core::Outing &outing : outings) {
        if (outing.type_edited)
            continue;
        const auto found = edited.find(outing.raw.id);
        if (found != edited.end())
            outing.type = found->second->type;
        else if (!types_.Find(outing.raw.id, outing.type))
            continue;
        outing.confirmed = true;
        if (input_.Set().CanEdit(outing.source))
            RememberType(outing);
    }
}

void LibraryDomain::ScanEnded(const std::string &error)
{
    if (!error.empty() && error != scan_error_)
        ReportError(model_, "Scanning " + model_.input_name + " failed: " + error);
    scan_error_ = error;
    hidden_ids_.clear();
    for (const core::DuplicateOuting &duplicate : library_.Duplicates())
        hidden_ids_.insert(duplicate.outing.raw.id);
}

// @impl 0f87-6b36-abc0-f55b
void LibraryDomain::TickRefresh()
{
    if (refreshing_) {
        const bool ended = !library_.Scanning();  // before Take(): nothing comes after
        const std::string error = library_.Take(fresh_);
        if (!ended)
            return;
        refreshing_ = false;
        if (edited_) {
            refresh_wanted_ = true;
        } else {
            ScanEnded(error);
            SettleTypes(fresh_);
            if (ReplaceOutings(model_, std::move(fresh_))) {
                model_.status = std::to_string(model_.outings.size()) + " outings from " + model_.input_name;
                core::LogLine("read again: %s", model_.status.c_str());
                LoadOverview(false);
            }
        }
        fresh_.clear();
        NextImport();
    }
    if (refresh_wanted_ && model_.importing < 0 && model_.import_queue.empty()) {
        refresh_wanted_ = edited_ = false;
        refreshing_ = true;
        library_.StartScan(&input_.Set(), &model_.types, &input_.Index());
    }
}

// @impl 0f87-6acd-ce40-0dd9
void LibraryDomain::Tick(Intents &)
{
    if (!scan_reported_) {
        const size_t known = model_.outings.size();
        const bool scanning = library_.Scanning();  // before Take(): nothing comes after
        const std::string error = library_.Take(model_.outings);
        if (model_.outings.size() != known)
            ++model_.outings_version;
        model_.scanning = scanning;
        model_.scanned = library_.Scanned();
        model_.scan_total = library_.Total();
        if (!scanning && input_.Ready()) {
            ScanEnded(error);
            SettleTypes(model_.outings);
            ++model_.outings_version;
        }
    } else {
        TickRefresh();
    }
    char status[160];
    if (model_.scanning) {
        std::snprintf(status, sizeof status, "Scanning %s... %zu / %zu", model_.input_name.c_str(), model_.scanned,
                      model_.scan_total);
        model_.status = status;
        return;
    }
    if (input_.Ready() && !scan_reported_) {
        scan_reported_ = true;
        std::snprintf(status, sizeof status, "%zu outings from %s", model_.outings.size(), model_.input_name.c_str());
        if (library_.Hidden() > 0)
            std::snprintf(status + std::strlen(status), sizeof status - std::strlen(status),
                          " (%zu duplicates hidden)", library_.Hidden());
        model_.status = status;
        core::LogLine("%s", status);
        // Then every track, for the overview map.
        LoadOverview(true);
    }
    overview_.Take(model_.tracks);
    model_.tracks_loading = overview_.Loading();
    model_.tracks_done = overview_.Done();
    model_.tracks_total = overview_.Total();
    if (model_.tracks_loading) {
        std::snprintf(status, sizeof status, "Loading tracks for the overview... %zu / %zu", model_.tracks_done,
                      model_.tracks_total);
        model_.status = status;
    } else if (scan_reported_ && !tracks_reported_) {
        tracks_reported_ = true;
        std::snprintf(status, sizeof status, "%zu outings, %zu tracks", model_.outings.size(), model_.tracks.size());
        model_.status = status;
        core::LogLine("%s", status);
    }
}

void LibraryDomain::Shutdown()
{
    library_.Wait();
    overview_.Stop();
}

} // namespace app
