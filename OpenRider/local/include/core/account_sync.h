/// @file
/// Bringing accounts up to date with their providers, in the background.
#pragma once

#include "core/input_set.h"

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace core {

/// Where the sync of an account is.
enum class SyncPhase {
    Idle,     ///< none asked
    Waiting,  ///< after the others
    Running,  ///< going on
    Done,     ///< up to date
    Failed,   ///< see the error
    Stopped,  ///< by the user; what was fetched is kept
};

/// The sync of one account.
struct SyncState {
    SyncPhase phase = SyncPhase::Idle;  ///< where it is
    size_t done = 0;                    ///< items done
    size_t total = 0;                   ///< items to do, 0 while unknown
    std::string text;                   ///< what is being done
    std::string error;                  ///< why it failed
};

// @impl 0f87-6b36-abc0-f575
/// Syncs the sources of an InputSet one after the other, on a thread of its
/// own. One failing does not keep the next from its turn.
class AccountSync {
public:
    /// Stops a running sync.
    ~AccountSync();

    /// Starts syncing every source of `inputs` that replicates its provider;
    /// nothing if a sync is running.
    /// @param inputs the sources; must outlive the sync, and not change
    void Start(const InputSet *inputs);

    /// A sync is running.
    bool Running() const { return running_.load(); }

    /// Asks a running sync to stop, without waiting.
    void Cancel() { stop_ = true; }

    /// Stops a running sync and waits for it.
    void Stop();

    /// The state of each source, in the order of the InputSet.
    std::vector<SyncState> States() const;

private:
    /// The sync, run on the worker thread.
    void Run(const InputSet *inputs);

    std::thread worker_;                ///< runs Run()
    std::atomic<bool> running_{false};  ///< a sync is running
    std::atomic<bool> stop_{false};     ///< asks the worker to stop
    mutable std::mutex mutex_;          ///< guards states_
    std::vector<SyncState> states_;     ///< by source
};

} // namespace core
