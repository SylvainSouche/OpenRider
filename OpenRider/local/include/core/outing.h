/// @file
/// An outing as the application knows it.
#pragma once

#include "core/activity_type.h"

#include <openrider/input.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

namespace core {

/// One outing of the library.
struct Outing {
    or_outing raw;              ///< as delivered by the input plugin; its id the application's (InputSet::Assign)
    ActivityType type;          ///< the user's if settled, else resolved from the source's
    size_t source = 0;          ///< index of its source in the InputSet
    bool confirmed = true;      ///< its type is settled (else the user is asked to confirm it)
    bool type_edited = false;   ///< its type is an edit kept by its source
    bool hidden = false;        ///< the user deleted it: kept, not shown
    std::string removed = {};   ///< when it was found gone from its provider, "" if it is there

    /// The same outing in every respect.
    bool SameAs(const Outing &other) const
    {
        return std::memcmp(&raw, &other.raw, sizeof raw) == 0 && type == other.type && source == other.source &&
               confirmed == other.confirmed && type_edited == other.type_edited;
    }

    /// Whether the source recorded times: a GPX route has none (its
    /// duration is NaN), so nothing is measured against the clock.
    bool Timed() const { return !std::isnan(raw.duration_s); }
};

} // namespace core
