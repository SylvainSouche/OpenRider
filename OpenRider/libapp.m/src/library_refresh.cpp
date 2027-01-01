#include "app/library_refresh.h"

#include <algorithm>
#include <map>
#include <string>

namespace app {

// @impl 0f87-6b36-abc0-f55b
bool ReplaceOutings(AppModel &model, std::vector<core::Outing> fresh)
{
    std::map<std::string, size_t> place;  // in `fresh`, by id
    for (size_t i = 0; i < fresh.size(); ++i)
        place[fresh[i].raw.id] = i;
    for (const core::Outing &old : model.outings)
        if (const auto found = place.find(old.raw.id); found != place.end() && !old.confirmed && !fresh[found->second].confirmed)
            fresh[found->second].type = old.type;
    if (std::equal(fresh.begin(), fresh.end(), model.outings.begin(), model.outings.end(),
                   [](const core::Outing &a, const core::Outing &b) { return a.SameAs(b); }))
        return false;
    if (const core::Outing *selected = model.SelectedOuting()) {
        const auto found = place.find(selected->raw.id);
        model.selected = found == place.end() ? -1 : static_cast<int>(found->second);
    }
    std::vector<ComparedRun> &runs = model.comparison.runs;
    const size_t compared = runs.size();
    runs.erase(std::remove_if(runs.begin(), runs.end(),
                              [&](const ComparedRun &run) { return !place.count(model.outings[run.outing].raw.id); }),
               runs.end());
    for (ComparedRun &run : runs)
        run.outing = place.at(model.outings[run.outing].raw.id);
    if (runs.size() != compared)
        ++model.comparison.runs_version;
    model.outings = std::move(fresh);
    ++model.outings_version;
    return true;
}

} // namespace app
