#include "core/accounts.h"

#include <cJSON.h>

#include <algorithm>
#include <cctype>
#include <iterator>

namespace core {

namespace {

// The text member `name` of `item`, `otherwise` if it has none.
std::string Text(const cJSON *item, const char *name, const std::string &otherwise)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(item, name);
    return cJSON_IsString(v) ? v->valuestring : otherwise;
}

// `item` printed as JSON.
std::string Printed(const cJSON *item)
{
    char *text = cJSON_PrintUnformatted(item);
    const std::string out = text ? text : "";
    cJSON_free(text);
    return out;
}

// `name` can be part of a file name on every platform.
bool PlainName(const std::string &name)
{
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_';
    });
}

} // namespace

std::vector<Account> AccountsOf(const std::string &json, const std::vector<std::string> &providers,
                                std::vector<std::string> &problems)
{
    std::vector<Account> listed;
    cJSON *root = json.empty() ? nullptr : cJSON_Parse(json.c_str());
    if (!json.empty() && !cJSON_IsArray(root))
        problems.push_back("not a JSON list of accounts");
    const cJSON *list = cJSON_IsArray(root) ? root : nullptr;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, list)
    {
        Account account;
        account.provider = Text(item, "provider", "");
        account.name = Text(item, "account", account.name);
        account.person = Text(item, "person", account.person);
        if (const cJSON *config = cJSON_GetObjectItemCaseSensitive(item, "config"); cJSON_IsObject(config))
            account.config = Printed(config);
        const std::string label = "account \"" + account.name + "\" of \"" + account.provider + "\"";
        // Names differing only by case would share a file on some systems.
        auto same = [&](const Account &other) {
            return other.provider == account.provider && other.name.size() == account.name.size() &&
                   std::equal(other.name.begin(), other.name.end(), account.name.begin(), [](unsigned char a, unsigned char b) {
                       return std::tolower(a) == std::tolower(b);
                   });
        };
        if (std::find(providers.begin(), providers.end(), account.provider) == providers.end())
            problems.push_back(label + ": no such input plugin");
        else if (!PlainName(account.name))
            problems.push_back(label + ": the name takes letters, digits, '-' and '_' only");
        else if (std::any_of(listed.begin(), listed.end(), same))
            problems.push_back(label + ": listed twice");
        else
            listed.push_back(account);
    }
    cJSON_Delete(root);
    std::vector<Account> accounts;
    for (const std::string &provider : providers) {
        const size_t before = accounts.size();
        std::copy_if(listed.begin(), listed.end(), std::back_inserter(accounts),
                     [&](const Account &a) { return a.provider == provider; });
        if (accounts.size() == before) {
            Account standard;
            standard.provider = provider;
            accounts.push_back(standard);
        }
    }
    return accounts;
}

std::string WithMember(const std::string &config, const std::string &name, const std::string &value)
{
    cJSON *root = config.empty() ? cJSON_CreateObject() : cJSON_Parse(config.c_str());
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return config;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(root, name.c_str());
    cJSON_AddStringToObject(root, name.c_str(), value.c_str());
    const std::string out = Printed(root);
    cJSON_Delete(root);
    return out;
}

std::string MemberOf(const std::string &config, const std::string &name)
{
    cJSON *root = config.empty() ? nullptr : cJSON_Parse(config.c_str());
    const std::string value = Text(root, name.c_str(), "");
    cJSON_Delete(root);
    return value;
}

std::string AccountStore(const std::string &support, const Account &account)
{
    return support + "/providers/" + account.provider + "-" + account.name + ".sqlite";
}

} // namespace core
