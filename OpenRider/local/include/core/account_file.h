/// @file
/// The file listing the user's accounts, and opening them (module-level
/// utilities).
#pragma once

#include "core/accounts.h"
#include "core/input_set.h"

#include <openrider/input.h>
#include <openrider/sdk/result.h>

#include <string>

namespace core {

/// The content of `path`, "" if it cannot be read.
std::string ReadTextFile(const std::string &path);

/// Writes the list of accounts `json` to `path`, atomically; what was there
/// is kept beside it as `<path>.bak`.
openrider::sdk::Status WriteAccountFile(const std::string &path, const std::string &json);

/// Opens `account` with its provider's plugin.
/// @param account the account
/// @param vtable the plugin's functions
/// @param support folder of the user's application data: the account's
///        database goes under it, and a GPX account's files by default
/// @return the open source, or the plugin's error
openrider::sdk::Result<InputSet::Source> OpenAccount(const Account &account, const or_input_vtable *vtable,
                                                     const std::string &support);

} // namespace core
