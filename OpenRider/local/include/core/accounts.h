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

    /// Every field is the same.
    bool operator==(const Account &) const = default;
};

/// What the application knows of a provider beyond its plugin.
struct ProviderTraits {
    std::string label;        ///< shown to the user, e.g. "Garmin Connect"
    std::string member;       ///< member of the configuration the user sets, "" if none
    std::string member_label; ///< what it is, e.g. "API key file"
    std::string member_hint;  ///< what it is when not set
    std::string types;        ///< table its outings' types resolve with
    int rank = 0;             ///< place among the providers: the lower wins for an outing both have
    bool standard = true;     ///< has an account until the user makes a list
};

/// The traits of provider `provider`; those of an unknown one go by its name.
ProviderTraits TraitsOf(const std::string &provider);

// @impl 0f87-6b36-9001-135a
/// The accounts `json` lists, in its order (the earlier wins for an outing
/// two of them have):
///
///     [{"provider": "garmindb", "account": "alice", "person": "Alice",
///       "config": {"base_dir": "/data/alice"}}]
///
/// Without a list ("", or one that cannot be read) there is one account for
/// each standard one of `providers`. An entry that cannot be used is left
/// out and told in `problems`.
std::vector<Account> AccountsOf(const std::string &json, const std::vector<std::string> &providers,
                                std::vector<std::string> &problems);

/// The JSON list of `accounts`, as AccountsOf() reads it.
std::string AccountsJson(const std::vector<Account> &accounts);

/// The JSON object `config` ("" for an empty one) with its text member
/// `name` set to `value`, or without it if `value` is empty; "" if nothing
/// is left. `config` as it is if it is no JSON object (the plugin will say
/// so).
std::string WithMember(const std::string &config, const std::string &name, const std::string &value);

/// The text member `name` of the JSON object `config`; "" if none.
std::string MemberOf(const std::string &config, const std::string &name);

/// File holding the database of account `account`, under the folder
/// `support` of the user's application data.
std::string AccountStore(const std::string &support, const Account &account);

} // namespace core
