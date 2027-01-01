// The accounts the application opens.

#include <atf-c++.hpp>

#include "core/account_file.h"
#include "core/accounts.h"
#include "testing/temp_dir.h"

#include <string>
#include <vector>

ATF_TEST_CASE_WITHOUT_HEAD(standard_accounts_until_there_is_a_list);
ATF_TEST_CASE_BODY(standard_accounts_until_there_is_a_list)
{
    std::vector<std::string> problems;
    const auto accounts = core::AccountsOf("", {"other", "gpx", "garmin", "garmindb"}, problems);
    ATF_REQUIRE(problems.empty());
    ATF_REQUIRE_EQ(accounts.size(), 3u);  // not garmin: it needs a key
    ATF_REQUIRE_EQ(accounts[0].provider, "garmindb");
    ATF_REQUIRE_EQ(accounts[1].provider, "gpx");
    ATF_REQUIRE_EQ(accounts[2].provider, "other");
    ATF_REQUIRE_EQ(accounts[0].config, "");
    ATF_REQUIRE_EQ(core::AccountStore("/s", accounts[1]), "/s/providers/gpx-default.sqlite");
    ATF_REQUIRE_EQ(core::AccountsOf("{oops", {"gpx"}, problems).size(), 1u);
    ATF_REQUIRE_EQ(problems.size(), 1u);
    ATF_REQUIRE(core::AccountsOf("[]", {"gpx"}, problems).empty());  // the user's choice
}

ATF_TEST_CASE_WITHOUT_HEAD(the_list_as_the_user_made_it);
ATF_TEST_CASE_BODY(the_list_as_the_user_made_it)
{
    std::vector<std::string> problems;
    const std::vector<std::string> providers = {"garmindb", "gpx"};
    const auto accounts = core::AccountsOf(
        "[{\"provider\":\"gpx\"},"
        " {\"provider\":\"garmindb\",\"account\":\"alice\",\"person\":\"Alice\",\"config\":{\"base_dir\":\"/a\"}},"
        " {\"provider\":\"garmindb\",\"account\":\"bob\",\"person\":\"Bob\"},"
        " {\"provider\":\"garmindb\",\"account\":\"Bob\"},"
        " {\"provider\":\"garmindb\",\"account\":\"../x\"},"
        " {\"provider\":\"strava\"}]",
        providers, problems);
    ATF_REQUIRE_EQ(problems.size(), 3u);  // twice, not a name, no such plugin
    ATF_REQUIRE_EQ(accounts.size(), 3u);
    ATF_REQUIRE_EQ(accounts[0].provider, "gpx");
    ATF_REQUIRE_EQ(accounts[1].person, "Alice");
    ATF_REQUIRE_EQ(core::MemberOf(accounts[1].config, "base_dir"), "/a");
    ATF_REQUIRE_EQ(accounts[2].name, "bob");
    // Written and read back, it is the same.
    problems.clear();
    ATF_REQUIRE(core::AccountsOf(core::AccountsJson(accounts), providers, problems) == accounts);
    ATF_REQUIRE(problems.empty());
    // In a file: the previous list is kept beside it.
    const std::string path = testing::TempDir("accounts") + "/accounts.json";
    ATF_REQUIRE_EQ(core::WriteAccountFile(path, "[1]").error, "");
    ATF_REQUIRE_EQ(core::WriteAccountFile(path, "[2]").error, "");
    ATF_REQUIRE_EQ(core::ReadTextFile(path), "[2]\n");
    ATF_REQUIRE_EQ(core::ReadTextFile(path + ".bak"), "[1]\n");
    ATF_REQUIRE(!core::WriteAccountFile(path + "/no/where", "[]").Ok());
}

ATF_TEST_CASE_WITHOUT_HEAD(members_of_a_configuration);
ATF_TEST_CASE_BODY(members_of_a_configuration)
{
    const std::string path = "C:\\Users\\a \"b\"";
    const std::string config = core::WithMember(core::WithMember("", "dir", "x"), "dir", path);
    ATF_REQUIRE_EQ(core::MemberOf(config, "dir"), path);
    ATF_REQUIRE_EQ(core::MemberOf(core::WithMember("{\"base_dir\":\"/a\"}", "store", "/s"), "base_dir"), "/a");
    ATF_REQUIRE_EQ(core::WithMember("{\"dir\":\"x\"}", "dir", ""), "");
    ATF_REQUIRE_EQ(core::WithMember("not json", "store", "/s"), "not json");
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, standard_accounts_until_there_is_a_list);
    ATF_ADD_TEST_CASE(tcs, the_list_as_the_user_made_it);
    ATF_ADD_TEST_CASE(tcs, members_of_a_configuration);
}
