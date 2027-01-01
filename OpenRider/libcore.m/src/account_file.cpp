#include "core/account_file.h"

#include "core/paths.h"
#include "core/plugin_thread.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace core {

namespace {

// `path` with a leading "~/" made the user's home folder.
std::string Expanded(const std::string &path)
{
    if (path.compare(0, 2, "~/") != 0)
        return path;
    const char *home = std::getenv("HOME");
    if (!home)
        home = std::getenv("USERPROFILE");  // Windows
    return home ? home + path.substr(1) : path;
}

} // namespace

std::string ReadTextFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

openrider::sdk::Status WriteAccountFile(const std::string &path, const std::string &json)
{
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << json << "\n";
        out.close();
        if (!out)
            return openrider::sdk::Status::Failure("cannot write " + temporary);
    }
    std::error_code ec;
    if (std::filesystem::exists(path, ec))
        std::filesystem::copy_file(path, path + ".bak", std::filesystem::copy_options::overwrite_existing, ec);
    if (!ec)
        std::filesystem::rename(temporary, path, ec);
    return ec ? openrider::sdk::Status::Failure("cannot write " + path + ": " + ec.message())
              : openrider::sdk::Status::Success();
}

openrider::sdk::Result<InputSet::Source> OpenAccount(const Account &account, const or_input_vtable *vtable,
                                                     const std::string &support)
{
    using Opened = openrider::sdk::Result<InputSet::Source>;
    InputSet::Source source;
    source.vtable = vtable;
    source.name = account.provider;
    const ProviderTraits traits = TraitsOf(account.provider);
    source.types = traits.types;
    source.account = account.name;
    source.person = account.person;
    source.store = AccountStore(support, account);
    std::string config = account.config;
    if (const std::string set = MemberOf(config, traits.member); !set.empty())
        config = WithMember(config, traits.member, Expanded(set));
    if (account.provider == "gpx") {
        // Files imported go in its folder; what they say of their type is
        // to be confirmed.
        source.confirm_types = true;
        source.import_dir = MemberOf(config, "dir");
        if (source.import_dir.empty())
            source.import_dir = support + (account.name == Account{}.name ? "/gpx" : "/gpx-" + account.name);
        MakeDirs(source.import_dir);
        config = WithMember(config, "dir", source.import_dir);
    }
    if (config.empty() && account.provider == "garmindb")
        config = ReadTextFile(support + "/garmindb.json");  // {"base_dir": "..."}, from before the accounts
    config = WithMember(config, "store", source.store);
    char err[512] = "";
    CallPlugin(vtable, [&] { source.handle = vtable->open(config.c_str(), err, sizeof err); });
    return source.handle ? Opened::Success(std::move(source))
                         : Opened::Failure("Cannot open " + account.provider + ": " + err);
}

} // namespace core
