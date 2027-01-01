// The accounts window. What is typed goes into the view model's list as it
// is edited; the accounts change when it is applied.

#include "file_dialog.h"
#include "views.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ui {

namespace {

// A text field on `text`.
// @return it was changed
bool TextField(const char *id, const char *hint, std::string &text, float width)
{
    char buffer[1024];
    std::snprintf(buffer, sizeof buffer, "%s", text.c_str());
    ImGui::SetNextItemWidth(width);
    if (!ImGui::InputTextWithHint(id, hint, buffer, sizeof buffer))
        return false;
    text = buffer;
    return true;
}

// The state of the open account like `account`: how its sync went, or why
// it could not be opened.
std::string StateText(const app::AppModel &model, const core::Account &account)
{
    for (const app::AccountState &state : model.accounts)
        if (state.account == account)
            return !state.error.empty() ? state.error : state.can_sync ? SyncText(state) : "read directly";
    return "not applied yet";
}

// A new account of `provider`: its name not taken, placed after those that
// win over it by default.
void AddAccount(std::vector<core::Account> &accounts, const std::string &provider)
{
    core::Account added;
    added.provider = provider;
    auto taken = [&] {
        return std::any_of(accounts.begin(), accounts.end(), [&](const core::Account &a) {
            return a.provider == added.provider && a.name == added.name;
        });
    };
    for (int n = 2; taken(); ++n)
        added.name = "account" + std::to_string(n);
    const int rank = core::TraitsOf(provider).rank;
    accounts.insert(std::find_if(accounts.begin(), accounts.end(),
                                 [&](const core::Account &a) { return core::TraitsOf(a.provider).rank > rank; }),
                    added);
}

// The row of accounts[i].
// @return the list was changed
bool DrawAccount(const app::AppModel &model, std::vector<core::Account> &accounts, size_t i, app::Intents &out)
{
    core::Account &account = accounts[i];
    const core::ProviderTraits traits = core::TraitsOf(account.provider);
    const std::string state = StateText(model, account);  // before it is edited
    bool changed = false;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(traits.label.c_str());
    ImGui::TableNextColumn();
    changed |= TextField("##name", "name", account.name, 100.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Letters, digits, '-' and '_'. Each name has its own copy of the outings:\nrenaming an account starts a new one.");
    ImGui::TableNextColumn();
    changed |= TextField("##person", "whose", account.person, 100.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Whose outings they are. One recorded in two accounts\nof the same person is shown once.");
    ImGui::TableNextColumn();
    if (!traits.member.empty()) {
        std::string value = core::MemberOf(account.config, traits.member);
        if (TextField("##setting", traits.member_hint.c_str(), value, 300.0f)) {
            account.config = core::WithMember(account.config, traits.member, value);
            changed = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", traits.member_label.c_str());
        if (traits.member == "key_file") {
            ImGui::SameLine();
            if (ImGui::Button("Choose...")) {
                if (const std::string missing = FileBrowserMissing(); !missing.empty()) {
                    out.PushText(app::IntentKind::ReportError, missing);
                } else if (const std::vector<std::string> files = ChooseFiles("File holding the API key", ""); !files.empty()) {
                    account.config = core::WithMember(account.config, traits.member, files.front());
                    changed = true;
                }
            }
        }
    }
    ImGui::TableNextColumn();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 270.0f);
    ImGui::TextDisabled("%s", state.c_str());
    ImGui::PopTextWrapPos();
    ImGui::TableNextColumn();
    ImGui::BeginDisabled(i == 0);
    if (ImGui::ArrowButton("##up", ImGuiDir_Up)) {
        std::swap(accounts[i], accounts[i - 1]);
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(i + 1 == accounts.size());
    if (ImGui::ArrowButton("##down", ImGuiDir_Down)) {
        std::swap(accounts[i], accounts[i + 1]);
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Remove")) {
        accounts.erase(accounts.begin() + static_cast<long>(i));
        changed = true;
    }
    return changed;
}

} // namespace

std::string SyncText(const app::AccountState &state)
{
    const core::SyncState &sync = state.sync;
    switch (sync.phase) {
    case core::SyncPhase::Waiting: return "waiting";
    case core::SyncPhase::Running:
        return (sync.text.empty() ? "synchronizing" : sync.text) +
               (sync.total ? "  " + std::to_string(sync.done) + " / " + std::to_string(sync.total) : "");
    case core::SyncPhase::Done: return "up to date";
    case core::SyncPhase::Failed: return sync.error;
    case core::SyncPhase::Stopped: return "stopped";
    case core::SyncPhase::Idle: break;
    }
    return "";
}

// @impl 0f87-6b36-abc0-b104
void DrawAccountsWindow(const app::AppModel &model, const app::MainViewModel &view_model, app::Intents &out)
{
    if (!view_model.show_accounts || !model.errors.empty())
        return;
    const char *title = "Accounts";
    if (!ImGui::IsPopupOpen(title))
        ImGui::OpenPopup(title);
    // Centred at any size: it grows with its content.
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::TextUnformatted("Where outings come from. An outing found in several accounts is shown from the first.");
    std::vector<core::Account> accounts = view_model.accounts;
    bool changed = false;
    if (ImGui::BeginTable("##accounts", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        for (const char *column : {"Provider", "Name", "Person", "Settings", "State", ""})
            ImGui::TableSetupColumn(column);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < accounts.size() && !changed; ++i) {
            ImGui::PushID(static_cast<int>(i));
            changed = DrawAccount(model, accounts, i, out);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::BeginCombo("##add", "Add an account...")) {
        for (const std::string &provider : model.providers)
            if (ImGui::Selectable(core::TraitsOf(provider).label.c_str())) {
                AddAccount(accounts, provider);
                changed = true;
            }
        ImGui::EndCombo();
    }
    ImGui::Separator();
    bool close = false;
    if (ImGui::Button("Apply", ImVec2(90.0f, 0.0f))) {
        app::Intent apply{app::IntentKind::SetAccounts};
        apply.accounts = accounts;
        out.Push(std::move(apply));
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
        close = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Removing an account keeps its files.");
    ImGui::EndPopup();
    if (close) {
        out.Push(app::IntentKind::ShowAccounts, 0);
    } else if (changed) {
        app::Intent edit{app::IntentKind::EditAccounts};
        edit.accounts = std::move(accounts);
        out.Push(std::move(edit));
    }
}

} // namespace ui
