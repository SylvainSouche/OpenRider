/// @file
/// The accounts domain: which accounts are open, and bringing them up to
/// date with their providers.
#pragma once

#include "app/app_model.h"
#include "app/input_source.h"
#include "app/model_domain.h"

#include "core/account_sync.h"

#include <chrono>
#include <map>
#include <string>

namespace app {

// @impl 0f87-6b36-abc0-f686
/// Opens the accounts the user lists, syncs them in the background, and has
/// the library read again when that brought something.
class AccountsDomain : public ModelDomain {
public:
    /// @param model the model; must outlive the domain
    /// @param input where accounts are opened; must outlive the domain
    AccountsDomain(AppModel &model, InputSource &input) : model_(model), input_(input) {}

    /// Adds an input plugin accounts can be opened with.
    /// @param name the plugin's name
    /// @param vtable its functions
    void AddProvider(const std::string &name, const or_input_vtable *vtable);

    /// Opens the accounts listed in `<support>/accounts.json`, else the
    /// standard ones; problems are reported as errors.
    /// @param support folder of the user's application data
    void Open(const std::string &support);

    /// Closes every account and opens those now listed; no background work
    /// may be reading them.
    void Reopen();

    /// Adds a source already open.
    void Add(core::InputSet::Source source);

    /// Syncs every account that has a provider to sync with, in the
    /// background.
    /// @param asked the user asked for it: a failure is reported as an
    ///        error, else only told in the account's state
    void Sync(bool asked);

    /// SyncAccounts, StopSync, SetAccounts.
    bool Handles(IntentKind kind) const override;
    void Handle(const Intent &intent, Intents &out) override;
    void Tick(Intents &out) override;
    void Shutdown() override;

private:
    /// Makes `accounts` the user's list, if they can be.
    void SetAccounts(const std::vector<core::Account> &accounts, Intents &out);

    AppModel &model_;     ///< the model this domain changes
    InputSource &input_;  ///< the open accounts
    std::map<std::string, const or_input_vtable *> providers_;  ///< by plugin name
    std::string support_;     ///< folder of the user's application data
    core::AccountSync sync_;  ///< the sync
    bool asked_ = false;      ///< the running sync was asked for by the user
    std::chrono::steady_clock::time_point refreshed_;  ///< when a running sync last had the library read again
};

} // namespace app
