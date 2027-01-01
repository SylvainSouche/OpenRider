/// @file
/// Replacing the model's outings by those of a later scan (module-level
/// utilities).
#pragma once

#include "app/app_model.h"

#include "core/outing.h"

#include <vector>

namespace app {

/// Makes `fresh` the model's outings, if they differ. What refers to an
/// outing follows it: the selection, the compared runs (those of outings no
/// longer there go), a type chosen and not yet confirmed.
/// @return the outings changed
bool ReplaceOutings(AppModel &model, std::vector<core::Outing> fresh);

} // namespace app
