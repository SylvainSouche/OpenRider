#include "app/comparison_view_controller.h"

#include <algorithm>
#include <string>

namespace app {

void ComparisonViewController::Tick(const AppModel &model)
{
    const SegmentComparison &comparison = model.comparison;
    if (comparison.generation != generation_) {
        generation_ = comparison.generation;
        view_model_.group = comparison.groups.empty() ? 0 : comparison.groups.size() - 1;
    } else if (comparison.runs_version == runs_version_ && view_model_.shown.size() == comparison.runs.size()) {
        return;
    }
    runs_version_ = comparison.runs_version;
    ShowGroup(model);
    view_model_.hovering = false;
}

// @impl 0f87-6b0b-08cc-11d4
void ComparisonViewController::ShowGroup(const AppModel &model)
{
    const SegmentComparison &comparison = model.comparison;
    const ComparisonGroup *group = view_model_.group < comparison.groups.size() ? &comparison.groups[view_model_.group] : nullptr;
    view_model_.listed.assign(comparison.runs.size(), true);
    for (size_t r = 0; group != nullptr && r < comparison.runs.size(); ++r) {
        const std::string id = comparison.runs[r].outing < model.outings.size() ? model.outings[comparison.runs[r].outing].raw.id : "";
        view_model_.listed[r] = std::binary_search(group->route_ids.begin(), group->route_ids.end(), id);
    }
    view_model_.shown = view_model_.listed;
}

void ComparisonViewController::Handle(const Intent &intent, const AppModel &model)
{
    const int graph_count = static_cast<int>(view_model_.graphs.size());
    switch (intent.kind) {
    case IntentKind::SelectComparisonGroup:
        if (intent.i >= 0 && intent.i < static_cast<int>(model.comparison.groups.size())) {
            view_model_.group = static_cast<size_t>(intent.i);
            ShowGroup(model);
            view_model_.hovering = false;
        }
        break;
    case IntentKind::ToggleComparedRun:
        if (intent.i >= 0 && intent.i < static_cast<int>(view_model_.shown.size()) && view_model_.listed[static_cast<size_t>(intent.i)])
            view_model_.shown[static_cast<size_t>(intent.i)] = !view_model_.shown[static_cast<size_t>(intent.i)];
        break;
    case IntentKind::ShowAllComparedRuns:
        for (size_t r = 0; r < view_model_.shown.size(); ++r)
            view_model_.shown[r] = intent.i != 0 && view_model_.listed[r];
        break;
    case IntentKind::SetComparisonXAxis:
        view_model_.xaxis = static_cast<openrider::sdk::XAxis>(intent.i);
        view_model_.hovering = false;
        break;
    case IntentKind::ComparisonHover:
        view_model_.hovering = true;
        view_model_.hover_x = intent.x;
        break;
    case IntentKind::ComparisonHoverEnd:
        view_model_.hovering = false;
        break;
    case IntentKind::AddComparisonGraph:
        view_model_.graphs.push_back(openrider::sdk::SeriesSpec{});
        break;
    case IntentKind::RemoveComparisonGraph:
        if (graph_count > 1 && intent.i >= 0 && intent.i < graph_count)
            view_model_.graphs.erase(view_model_.graphs.begin() + intent.i);
        break;
    case IntentKind::SetComparisonGraphSpec:
        if (intent.i >= 0 && intent.i < graph_count)
            view_model_.graphs[static_cast<size_t>(intent.i)] = intent.spec;
        break;
    default:
        break;
    }
}

} // namespace app
