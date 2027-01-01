/// @file
/// One Garmin account: its replica, and how it is brought up to date.
#pragma once

#include "garmin/garmin_api.h"

#include <openrider/input.h>
#include <openrider/provider/provider_store.h>
#include <openrider/sdk/result.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace garmin {

// @impl 0f87-6b36-9e83-7141
/// The user's activities at Garmin, replicated in the account's database:
/// Garmin's summary of each and its original FIT file. Listing and loading
/// use the replica alone. Thread-safe; a sync does not hold the others up.
class GarminAccount {
public:
    /// Told of a sync's progress; returns false to cancel it.
    using Progress = std::function<bool(size_t done, size_t total, const std::string &text)>;

    /// @param transport carries the requests to Garmin
    /// @param sleep pauses between them
    GarminAccount(HttpTransport transport, GarminApi::Sleep sleep);

    /// Opens the account described by the JSON text `config` (may be null):
    ///  - "store": its database;
    ///  - "key_file": the file holding the user's API key, read at each sync
    ///    only ("~/" is the home folder; by default the file Garmin's own
    ///    client uses, ~/.config/garmin/connect-personal-api-key);
    ///  - "recent": sync only that many of the latest activities;
    ///  - "base_url": Garmin's address.
    openrider::sdk::Status Open(const char *config);

    /// The replica's outings, by date: those whose file is here, or has been
    /// found not to exist. The others follow once downloaded.
    openrider::sdk::Result<std::vector<or_outing>> Outings();

    /// The points of outing `id`; none if Garmin has no recording of it.
    openrider::sdk::Result<std::vector<or_point>> Points(const std::string &id);

    /// Brings the replica up to date: every activity's summary, then the
    /// files it lacks, the latest first. An activity no longer listed is held
    /// to be removed only once Garmin, asked about it, says so.
    openrider::sdk::Status Sync(const Progress &progress);

    /// Runs `use` on the store, for the user's edits, when no part of a sync
    /// is writing to it.
    int WithStore(const std::function<int(openrider::provider::ProviderStore &)> &use);

private:
    /// Sync(), telling `progress`, and asking `keep_going` in between.
    openrider::sdk::Status SyncAll(const Progress &progress, const KeepGoing &keep_going);

    /// Lists the account's activities and records their summaries.
    /// @param api asks Garmin
    /// @param progress told of each page, may cancel
    /// @param listed receives their ids
    openrider::sdk::Status SyncSummaries(GarminApi &api, const Progress &progress, std::vector<std::string> &listed);

    /// Records which of the known activities are gone, `listed` being there.
    openrider::sdk::Status SyncRemovals(GarminApi &api, const Progress &progress, std::vector<std::string> listed);

    /// Downloads the files the replica lacks, of the `listed` activities.
    openrider::sdk::Status SyncFiles(GarminApi &api, const Progress &progress, const std::vector<std::string> &listed);

    HttpTransport transport_;                   ///< carries the requests
    GarminApi::Sleep sleep_;                    ///< pauses between them
    std::string base_url_;                      ///< Garmin's address
    std::string key_file_;                      ///< where the user's key is
    size_t recent_ = 0;                         ///< latest activities to sync, 0 for all
    std::mutex sync_mutex_;                     ///< one sync at a time
    std::mutex data_mutex_;                     ///< guards the use of the store's database
    openrider::provider::ProviderStore store_;  ///< the replica and the edits
};

} // namespace garmin
