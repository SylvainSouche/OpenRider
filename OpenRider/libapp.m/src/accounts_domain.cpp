#include "app/accounts_domain.h"

#include "app/reports.h"

#include "core/account_file.h"
#include "core/log.h"

namespace app {

namespace {

// How often a long sync shows what it has brought so far.
constexpr std::chrono::seconds kRefreshEvery{30};

} // namespace

void AccountsDomain::AddProvider(const std::string &name, const or_input_vtable *vtable)
{
    if (providers_.emplace(name, vtable).second)
        model_.providers.push_back(name);
}

void AccountsDomain::Open(const std::string &support)
{
    support_ = support;
    std::vector<std::string> problems;
    for (const core::Account &account :
         core::AccountsOf(core::ReadTextFile(support_ + "/accounts.json"), model_.providers, problems)) {
        openrider::sdk::Result<core::InputSet::Source> opened =
            core::OpenAccount(account, providers_.at(account.provider), support_);
        if (opened.Ok()) {
            Add(std::move(opened.value));
            model_.accounts.back().account = account;
            core::LogLine("opened %s", AccountLabel(account).c_str());
        } else {
            ReportError(model_, opened.error);
            AccountState failed;
            failed.account = account;
            failed.error = opened.error;
            model_.accounts.push_back(failed);
        }
    }
    for (const std::string &problem : problems)
        ReportError(model_, "accounts.json: " + problem);
}

void AccountsDomain::Reopen()
{
    input_.Set().Clear();
    model_.accounts.clear();
    model_.input_name.clear();
    model_.can_import = false;
    Open(support_);
}

void AccountsDomain::Add(core::InputSet::Source source)
{
    AccountState state;
    state.account.provider = source.name;
    state.account.name = source.account;
    state.account.person = source.person;
    model_.input_name += (model_.input_name.empty() ? "" : " + ") + source.name;
    if (source.account != core::Account{}.name)
        model_.input_name += " (" + source.account + ")";
    model_.can_import = model_.can_import || !source.import_dir.empty();
    state.source = static_cast<int>(input_.Set().Sources().size());
    input_.Add(std::move(source));
    state.can_sync = input_.Set().CanSync(static_cast<size_t>(state.source));
    model_.accounts.push_back(std::move(state));
}

void AccountsDomain::Sync(bool asked)
{
    asked_ = asked;
    if (sync_.Running())
        return;
    bool any = false;
    for (AccountState &state : model_.accounts) {
        state.sync = {};
        if (state.can_sync)
            state.sync.phase = core::SyncPhase::Waiting;
        any = any || state.can_sync;
    }
    if (!any)
        return;
    refreshed_ = std::chrono::steady_clock::now();
    model_.syncing = true;
    sync_.Start(&input_.Set());
}

bool AccountsDomain::Handles(IntentKind kind) const
{
    return kind == IntentKind::SyncAccounts || kind == IntentKind::StopSync || kind == IntentKind::SetAccounts;
}

void AccountsDomain::Handle(const Intent &intent, Intents &out)
{
    switch (intent.kind) {
    case IntentKind::SyncAccounts:
        Sync(true);
        // What needs no sync may have changed too: GarminDB, a folder.
        out.Push(IntentKind::RescanLibrary);
        break;
    case IntentKind::StopSync:
        sync_.Cancel();
        break;
    case IntentKind::SetAccounts:
        SetAccounts(intent.accounts, out);
        break;
    default:
        break;
    }
}

void AccountsDomain::SetAccounts(const std::vector<core::Account> &accounts, Intents &out)
{
    std::vector<std::string> problems;
    const std::string json = core::AccountsJson(accounts);
    core::AccountsOf(json, model_.providers, problems);
    if (problems.empty())
        if (const openrider::sdk::Status written = core::WriteAccountFile(support_ + "/accounts.json", json); !written.Ok())
            problems.push_back(written.error);
    for (const std::string &problem : problems)
        ReportError(model_, "Accounts: " + problem);
    if (!problems.empty())
        return;  // still being edited
    out.Push(IntentKind::ShowAccounts, 0);
    out.Push(IntentKind::ReopenAccounts);
}

// @impl 0f87-6b36-abc0-f686
void AccountsDomain::Tick(Intents &out)
{
    if (!model_.syncing)
        return;
    model_.syncing = sync_.Running();  // before the states: the last ones are then final
    const std::vector<core::SyncState> states = sync_.States();
    bool ended = false, advanced = false;
    for (AccountState &state : model_.accounts) {
        if (!state.can_sync || static_cast<size_t>(state.source) >= states.size())
            continue;
        const core::SyncPhase before = state.sync.phase;
        state.sync = states[static_cast<size_t>(state.source)];
        const core::SyncPhase now = state.sync.phase;
        advanced = advanced || (now == core::SyncPhase::Running && state.sync.done > 0);
        if (now == before || now == core::SyncPhase::Waiting || now == core::SyncPhase::Running)
            continue;
        ended = true;
        const std::string label = AccountLabel(state.account);
        core::LogLine("sync of %s: %s", label.c_str(),
                      now == core::SyncPhase::Done      ? "done"
                      : now == core::SyncPhase::Stopped ? "stopped"
                                                        : state.sync.error.c_str());
        if (now == core::SyncPhase::Failed && asked_)
            ReportError(model_, label + ": " + state.sync.error);
    }
    // A long sync shows its outings as they come; not under the segment
    // networks, built again at each change.
    const auto now = std::chrono::steady_clock::now();
    if (ended || (advanced && !model_.show_segments && now - refreshed_ >= kRefreshEvery)) {
        refreshed_ = now;
        out.Push(IntentKind::RescanLibrary);
    }
}

void AccountsDomain::Shutdown()
{
    sync_.Stop();
    model_.syncing = false;
}

} // namespace app
