/// @file
/// Reading the outings of one input source (module-level utilities).
#pragma once

#include "core/input_set.h"
#include "core/outing.h"
#include "core/type_catalog.h"

#include <functional>
#include <string>
#include <vector>

namespace core {

/// An outing recorded by an earlier source too.
struct DuplicateOuting {
    Outing outing;     ///< the one left out
    std::string kept;  ///< the application's id of the one shown instead
};

/// The outings of one source, as a scan reads them.
struct SourceScan {
    std::vector<Outing> outings;              ///< to show: read, typed, assigned to the source
    std::vector<Outing> withheld;             ///< hidden by the user, or gone from the provider
    std::vector<DuplicateOuting> duplicates;  ///< left out as duplicates of `earlier`
    bool complete = false;                    ///< the plugin listed everything it has
    std::string error;                        ///< the plugin's error, "" if none
};

/// Reads every outing of source `source` of `inputs` now: types resolved
/// with the source's table (unconfirmed if the source asks), then the
/// source's attributes applied (the type the user settled, hidden, removed),
/// each outing assigned to the source; an outing duplicating one of
/// `earlier` (start within a minute, distance within 15% when both are
/// known) left out.
/// @param inputs the sources; told which outings are `source`'s
/// @param catalog resolves outing types
/// @param source index of the source to read
/// @param earlier outings of the sources already read
/// @param progress told of each outing read (done, total), if set
SourceScan ScanSource(InputSet &inputs, const TypeCatalog &catalog, size_t source,
                      const std::vector<or_outing> &earlier,
                      const std::function<void(size_t, size_t)> &progress = {});

} // namespace core
