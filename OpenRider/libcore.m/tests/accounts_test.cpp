// The accounts the application opens.

#include <atf-c++.hpp>

#include "core/accounts.h"

#include <string>
#include <vector>

ATF_TEST_CASE_WITHOUT_HEAD(one_default_account_per_provider);
ATF_TEST_CASE_BODY(one_default_account_per_provider)
{
    std::vector<std::string> problems;
    const auto accounts = core::AccountsOf("", {"garmindb", "gpx"}, problems);
    ATF_REQUIRE(problems.empty());
    ATF_REQUIRE_EQ(accounts.size(), 2u);
    ATF_REQUIRE_EQ(accounts[0].provider, "garmindb");
    ATF_REQUIRE_EQ(accounts[0].config, "");
    ATF_REQUIRE_EQ(core::AccountStore("/s", accounts[1]), "/s/providers/gpx-default.sqlite");
}

ATF_TEST_CASE_WITHOUT_HEAD(listed_accounts_replace_the_default);
ATF_TEST_CASE_BODY(listed_accounts_replace_the_default)
{
    std::vector<std::string> problems;
    const auto accounts = core::AccountsOf(
        "[{\"provider\":\"garmindb\",\"account\":\"alice\",\"person\":\"Alice\",\"config\":{\"base_dir\":\"/a\"}},"
        " {\"provider\":\"garmindb\",\"account\":\"bob\",\"person\":\"Bob\"},"
        " {\"provider\":\"garmindb\",\"account\":\"Bob\"},"
        " {\"provider\":\"garmindb\",\"account\":\"../x\"},"
        " {\"provider\":\"strava\"}]",
        {"garmindb", "gpx"}, problems);
    ATF_REQUIRE_EQ(problems.size(), 3u);  // twice, not a name, no such plugin
    ATF_REQUIRE_EQ(accounts.size(), 3u);
    ATF_REQUIRE_EQ(accounts[0].person, "Alice");
    ATF_REQUIRE_EQ(core::MemberOf(accounts[0].config, "base_dir"), "/a");
    ATF_REQUIRE_EQ(accounts[1].name, "bob");
    ATF_REQUIRE_EQ(accounts[2].provider, "gpx");
    ATF_REQUIRE_EQ(accounts[2].name, "default");
    problems.clear();
    ATF_REQUIRE_EQ(core::AccountsOf("{oops", {"gpx"}, problems).size(), 1u);
    ATF_REQUIRE_EQ(problems.size(), 1u);
}

ATF_TEST_CASE_WITHOUT_HEAD(members_of_a_configuration);
ATF_TEST_CASE_BODY(members_of_a_configuration)
{
    const std::string path = "C:\\Users\\a \"b\"";
    const std::string config = core::WithMember(core::WithMember("", "dir", "x"), "dir", path);
    ATF_REQUIRE_EQ(core::MemberOf(config, "dir"), path);
    ATF_REQUIRE_EQ(core::MemberOf(core::WithMember("{\"base_dir\":\"/a\"}", "store", "/s"), "base_dir"), "/a");
    ATF_REQUIRE_EQ(core::WithMember("not json", "store", "/s"), "not json");
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, one_default_account_per_provider);
    ATF_ADD_TEST_CASE(tcs, listed_accounts_replace_the_default);
    ATF_ADD_TEST_CASE(tcs, members_of_a_configuration);
}
