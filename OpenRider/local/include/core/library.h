/// @file
/// The outing library: outings read from an input plugin on a background
/// thread, with progress the GUI can poll.
#pragma once

#include "core/input_set.h"
#include "core/outing_index.h"
#include "core/source_scan.h"
#include "core/type_catalog.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace core {

/// Reads every outing of the input sources in the background: each source's
/// outings go into the combined table (OutingIndex), and the library's
/// outings come out of it. The owner polls Progress() and collects outings
/// with Take() while the scan runs.
class Library {
public:
    /// Waits for a running scan.
    ~Library();

    /// Starts reading the outings of every source of `inputs` in the
    /// background, one source after the other. Each outing's type resolves
    /// with its source's table; outings of a source whose types are to be
    /// confirmed come unconfirmed. An outing duplicating one of an earlier
    /// source of the same person (start within a minute, distance within
    /// 15% when both are known) is left out: the earlier source wins. So
    /// are the outings the user hid and those gone from their provider.
    /// @param inputs the sources; must outlive the scan (outing ids are
    ///        assigned to their source in it)
    /// @param catalog resolves outing types; must outlive the scan
    /// @param index the combined table; must outlive the scan
    void StartScan(InputSet *inputs, const TypeCatalog *catalog, OutingIndex *index);

    /// A scan is running.
    bool Scanning() const { return scanning_.load(); }

    /// Blocks until a running scan has finished.
    void Wait();

    /// Progress in [0,1], or -1 while the total is unknown.
    float Progress() const;

    /// Outings read so far by the running or last scan.
    size_t Scanned() const { return done_.load(); }

    /// Number of outings the input announced; 0 while unknown.
    size_t Total() const { return total_.load(); }

    /// Moves outings read so far into `out` (appending).
    /// @return the error of a finished scan, "" if none
    std::string Take(std::vector<Outing> &out);

    /// Outings left out of the finished scan as duplicates.
    size_t Hidden() const { return hidden_.load(); }

    /// Ids of the outings left out of the finished scan as duplicates.
    std::vector<std::string> HiddenIds();

private:
    /// The scan, run on the worker thread.
    void Run(InputSet *inputs, const TypeCatalog *catalog, OutingIndex *index);

    std::thread worker_;                 ///< runs Run()
    std::atomic<bool> scanning_{false};  ///< a scan is running
    std::atomic<size_t> done_{0};        ///< outings read
    std::atomic<size_t> total_{0};       ///< outings announced
    std::atomic<size_t> hidden_{0};      ///< duplicates left out
    std::mutex mutex_;              ///< guards pending_ and error_
    std::vector<Outing> pending_;   ///< read, not yet taken
    std::string error_;             ///< error of the finished scan
    std::vector<std::string> hidden_ids_;  ///< duplicates left out
};

} // namespace core
