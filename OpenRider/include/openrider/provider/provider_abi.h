/// @file
/// A plugin's side of the provider functions of the input ABI, over a
/// ProviderStore (module-level utilities).
#pragma once

#include <openrider/input.h>
#include <openrider/provider/provider_store.h>

#include <string>

namespace openrider::provider {

/// The text member `name` of the JSON object `config` given to open(); "" if
/// there is none, or no configuration.
std::string ConfigText(const char *config, const char *name);

/// Implements or_input_vtable::list_attributes over `store`.
int ListAttributes(ProviderStore &store, or_attribute_cb cb, void *user, char *err, size_t errlen);

/// Implements or_input_vtable::set_edit over `store`.
int SetEdit(ProviderStore &store, const char *outing_id, const char *key, const char *value, char *err, size_t errlen);

} // namespace openrider::provider
