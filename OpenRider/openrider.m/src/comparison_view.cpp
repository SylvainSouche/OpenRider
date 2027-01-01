// Segment comparison panel: the passages along a segment (or the outings
// through it, whole), newest first, with a check box each, beside the map;
// a group of those outings sharing the same segments chosen above; below,
// stacked graphs with one curve per shown passage, in the passage's
// colour.

#include "views.h"

#include <implot.h>

#include "core/long_date.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ui {

namespace {

// "h:mm:ss" without the hours when zero.
std::string ShortDuration(double seconds)
{
    const int total = static_cast<int>(seconds + 0.5);
    char text[32];
    if (total >= 3600)
        std::snprintf(text, sizeof text, "%d:%02d:%02d", total / 3600, (total / 60) % 60, total % 60);
    else
        std::snprintf(text, sizeof text, "%d:%02d", total / 60, total % 60);
    return text;
}

// "12 October 2026", with " (2)" for an outing's second passage.
std::string PassageLabel(const app::AppModel &model, const app::ComparedRun &run)
{
    std::string label = core::LongDate(model.outings[run.outing].raw.start_local, model.lang);
    if (run.pass > 1)
        label += " (" + std::to_string(run.pass) + ")";
    return label;
}

// One line per passage of the selected group's outings: its colour, a
// check box, the date, the time it took; a second passage of the same
// outing says so, and a passage against the segment's direction is marked
// with an arrow.
void DrawPassageList(const app::AppModel &model, const app::ComparisonViewModel &view_model, app::Intents &out)
{
    if (ImGui::SmallButton("All"))
        out.Push(app::IntentKind::ShowAllComparedRuns, 1);
    ImGui::SameLine();
    if (ImGui::SmallButton("None"))
        out.Push(app::IntentKind::ShowAllComparedRuns, 0);
    ImGui::Separator();
    for (size_t r = 0; r < model.comparison.runs.size(); ++r) {
        if (r >= view_model.listed.size() || !view_model.listed[r])
            continue;
        const app::ComparedRun &run = model.comparison.runs[r];
        const core::Outing &outing = model.outings[run.outing];
        ImGui::PushID(static_cast<int>(r));
        bool shown = r < view_model.shown.size() && view_model.shown[r];
        ImGui::PushStyleColor(ImGuiCol_CheckMark, RunColour(r));
        if (ImGui::Checkbox("##shown", &shown))
            out.Push(app::IntentKind::ToggleComparedRun, static_cast<int>(r));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::ColorButton("##colour", RunColour(r), ImGuiColorEditFlags_NoTooltip, ImVec2(10, 10));
        ImGui::SameLine();
        ImGui::Text("%s  %s %s", PassageLabel(model, run).c_str(), ShortDuration(run.duration_s).c_str(),
                    run.forward ? "" : "<-");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", outing.raw.name);
        ImGui::PopID();
    }
}

// Stacked graphs sharing the x axis: per graph, one curve (or stairs) per
// shown passage. On the distance axis a passage is placed by its position
// along the segment, so passages in both directions line up on the ground;
// on the time axis it starts at its entry into the segment. Whole outings
// are placed by their distance and time from the start. Over a graph,
// a cursor line and a tooltip with every shown passage's value there; the
// position is reported so that the map marks each passage there.
void DrawComparisonGraphs(const app::AppModel &model, const app::ComparisonViewModel &view_model, float height,
                          app::Intents &out)
{
    const int rows = static_cast<int>(view_model.graphs.size());
    if (!ImPlot::BeginSubplots("##comparison_graphs", rows, 1, ImVec2(-1.0f, height),
                               ImPlotSubplotFlags_LinkAllX | ImPlotSubplotFlags_NoTitle))
        return;
    const bool distance = view_model.xaxis == openrider::sdk::XAxis::Distance;
    const char *xlabel = model.comparison.whole ? (distance ? "distance from the start (km)" : "time from the start (min)")
                                                : (distance ? "along the segment (km)" : "time from entry (min)");
    bool any_hover = false;
    for (int g = 0; g < rows; ++g) {
        const openrider::sdk::SeriesSpec &spec = view_model.graphs[static_cast<size_t>(g)];
        char ylabel[64];
        std::snprintf(ylabel, sizeof ylabel, "%s (%s)", openrider::sdk::SeriesLabel(spec.kind), openrider::sdk::SeriesUnit(spec));
        char id[24];
        std::snprintf(id, sizeof id, "##comparison%d", g);
        if (!ImPlot::BeginPlot(id, ImVec2(-1.0f, 0.0f), g == 0 ? ImPlotFlags_None : ImPlotFlags_NoLegend))
            continue;
        ImPlot::SetupAxes(g == rows - 1 ? xlabel : nullptr, ylabel, ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        std::vector<openrider::sdk::Series> curves(model.comparison.runs.size());  // empty for a passage not shown
        for (size_t r = 0; r < curves.size() && r < view_model.shown.size(); ++r)
            if (view_model.shown[r])
                curves[r] = app::GraphSeries(model.comparison.runs[r].points, view_model.xaxis, spec);
        SetupValueScale(spec, curves, height / static_cast<float>(rows) - 3.0f * ImGui::GetTextLineHeight());
        struct Reading {
            size_t run;
            double value;
        };
        std::vector<Reading> readings;  // each shown passage's value at the cursor
        for (size_t r = 0; r < model.comparison.runs.size(); ++r) {
            if (r >= view_model.shown.size() || !view_model.shown[r])
                continue;
            const app::ComparedRun &run = model.comparison.runs[r];
            const std::string label = PassageLabel(model, run);
            ImPlotSpec style;
            style.LineColor = RunColour(r);
            const openrider::sdk::Series &series = curves[r];
            if (spec.type == openrider::sdk::GraphType::Histogram) {
                ImPlot::PlotStairs(label.c_str(), series.x.data(), series.y.data(), static_cast<int>(series.x.size()), style);
                continue;
            }
            std::vector<double> x(series.y.size());
            for (size_t k = 0; k < series.y.size(); ++k)
                x[k] = app::PassageX(run, view_model.xaxis, k < series.point_index.size() ? series.point_index[k] : k);
            ImPlot::PlotLine(label.c_str(), x.data(), series.y.data(), static_cast<int>(x.size()), style);
            if (view_model.hovering && !run.points.empty()) {
                const size_t point = app::PassagePointAt(run, view_model.xaxis, view_model.hover_x);
                if (point < series.y.size())
                    readings.push_back({r, series.y[point]});
            }
        }
        if (view_model.hovering) {
            ImPlotSpec cursor;
            cursor.LineColor = ImVec4(0.2f, 0.2f, 0.2f, 0.6f);
            ImPlot::PlotInfLines("##cursor", &view_model.hover_x, 1, cursor);
        }
        if (ImPlot::IsPlotHovered()) {
            any_hover = true;
            out.Push(app::IntentKind::ComparisonHover, 0, 0, ImPlot::GetPlotMousePos().x);
            if (view_model.hovering && !readings.empty()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s  %.2f", xlabel, view_model.hover_x);
                for (const Reading &reading : readings) {
                    ImGui::ColorButton("##colour", RunColour(reading.run), ImGuiColorEditFlags_NoTooltip, ImVec2(10, 10));
                    ImGui::SameLine();
                    const std::string label = PassageLabel(model, model.comparison.runs[reading.run]);
                    if (std::isnan(reading.value))
                        ImGui::Text("%s  -", label.c_str());
                    else
                        ImGui::Text("%s  %.1f %s", label.c_str(), reading.value, openrider::sdk::SeriesUnit(spec));
                }
                ImGui::EndTooltip();
            }
        }
        ImPlot::EndPlot();
    }
    ImPlot::EndSubplots();
    if (!any_hover && view_model.hovering)
        out.Push(app::IntentKind::ComparisonHoverEnd);
}

// "14 shared segments (6.2 km) - 4 outings", " (all)" for the last group.
std::string GroupLabel(const app::SegmentComparison &comparison, size_t index)
{
    const app::ComparisonGroup &group = comparison.groups[index];
    char text[96];
    std::snprintf(text, sizeof text, "%zu shared segment%s (%.1f km) - %zu outing%s%s", group.segments.size(),
                  group.segments.size() == 1 ? "" : "s", group.length_m / 1000.0, group.route_ids.size(),
                  group.route_ids.size() == 1 ? "" : "s", index + 1 == comparison.groups.size() ? " (all)" : "");
    return text;
}

// The check box comparing whole outings, and the combo choosing the group
// of outings compared.
// @impl 0f87-6b0b-08cc-275f
// @impl 0f87-6b0b-08cc-11d4
void DrawComparisonChoices(const app::AppModel &model, const app::ComparisonViewModel &view_model, app::Intents &out)
{
    const app::SegmentComparison &comparison = model.comparison;
    bool whole = comparison.whole;
    if (ImGui::Checkbox("Whole outings", &whole))
        out.Push(app::IntentKind::SetComparisonWhole, whole ? 1 : 0);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Compare the outings over their whole duration, not only along the segment");
    if (comparison.groups.empty())
        return;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(340.0f, ImGui::GetContentRegionAvail().x));
    const size_t selected = std::min(view_model.group, comparison.groups.size() - 1);
    if (ImGui::BeginCombo("Group", GroupLabel(comparison, selected).c_str())) {
        for (size_t g = 0; g < comparison.groups.size(); ++g)
            if (ImGui::Selectable(GroupLabel(comparison, g).c_str(), g == selected))
                out.Push(app::IntentKind::SelectComparisonGroup, static_cast<int>(g));
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Outings through the segment that share the same segments of the network");
}

} // namespace

// @impl 0f87-6ace-35a8-5c96
void DrawComparisonView(const app::AppModel &model, const ViewModels &view_models, TextureMirror &textures, app::Intents &out)
{
    const app::SegmentComparison &comparison = model.comparison;
    if (ImGui::SmallButton("< Back"))
        out.Push(app::IntentKind::CloseSegmentComparison);
    ImGui::SameLine();
    ImGui::Text("Segment (%s)  -  %.2f km  -  %zu %s", comparison.sport.c_str(), comparison.segment.length_m / 1000.0,
                comparison.runs.size(), comparison.whole ? "outings" : "passages");
    ImGui::SameLine();
    DrawComparisonChoices(model, view_models.comparison, out);

    // First row: the passages, and the map.
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float row_height = std::clamp(view_models.main.map_height > 0.0f ? view_models.main.map_height : avail.y * 0.45f,
                                        120.0f, std::max(120.0f, avail.y - 160.0f));
    const float list_width = std::min(300.0f, avail.x * 0.35f);
    ImGui::BeginChild("passages", ImVec2(list_width, row_height), ImGuiChildFlags_Borders);
    DrawPassageList(model, view_models.comparison, out);
    ImGui::EndChild();
    ImGui::SameLine();
    DrawMapView(model, view_models, textures, ImGui::GetContentRegionAvail().x, row_height, out);
    const float resized = Splitter("##split_comparison", false, avail.x, row_height);
    if (resized >= 0.0f)
        out.Push(app::IntentKind::ResizeMap, 0, 0, 0.0, resized);

    // Below: the graphs.
    DrawGraphControls(view_models.comparison.graphs, view_models.comparison.xaxis,
                      {app::IntentKind::SetComparisonXAxis, app::IntentKind::AddComparisonGraph,
                       app::IntentKind::RemoveComparisonGraph, app::IntentKind::SetComparisonGraphSpec},
                      out);
    DrawComparisonGraphs(model, view_models.comparison, ImGui::GetContentRegionAvail().y, out);
}

} // namespace ui
