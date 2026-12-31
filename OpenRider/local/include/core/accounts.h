/// @file
/// The accounts the application opens: which provider, whose, and how
/// (module-level utilities).
#pragma once

#include <string>
#include <vector>

namespace core {

/// One account at a provider: an input plugin opened once.
struct Account {
    std::string provider;          ///< the input plugin's name, e.g. "garmindb"
    std::string name = "default";  ///< unique for the provider: letters, digits, '-' and '_'
    std::string person = "me";     ///< whose outings they are
    std::string config;            ///< JSON object given to the plugin, "" for its defaults
};

// @impl 0f87-6b36-9001-135a
/// The accounts of `providers`, in their order: those `json` lists,
///
///     [{"provider": "garmindb", "account": "alice", "person": "Alice",
///       "config": {"base_dir": "/data/alice"}}]
///
/// and one default account for each provider it does not mention ("" lists
/// none). An entry that cannot be used is left out and told in `problems`.
std::vector<Account> AccountsOf(const std::string &json, const std::vector<std::string> &providers,
                                std::vector<std::string> &problems);

/// The JSON object `config` ("" for an empty one) with its text member
/// `name` set to `value`; `config` as it is if it is no JSON object (the
/// plugin will say so).
std::string WithMember(const std::string &config, const std::string &name, const std::string &value);

/// The text member `name` of the JSON object `config`; "" if none.
std::string MemberOf(const std::string &config, const std::string &name);

/// File holding the database of account `account`, under the folder
/// `support` of the user's application data.
std::string AccountStore(const std::string &support, const Account &account);

} // namespace core
