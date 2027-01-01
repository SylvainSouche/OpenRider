// Garmin input plugin: the user's activities, replicated from Garmin Connect
// through Garmin's official Personal API, behind the input ABI
// (openrider/input.h). Reads from Garmin only, with the user's own key.

#include "garmin/garmin_account.h"

#include <openrider/input.h>
#include <openrider/plugin.h>
#include <openrider/provider/provider_abi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

namespace {

using garmin::GarminAccount;

int Fail(char *err, size_t errlen, const std::string &message)
{
    if (err && errlen)
        std::snprintf(err, errlen, "%s", message.c_str());
    return 1;
}

GarminAccount &Account(void *handle) { return *static_cast<GarminAccount *>(handle); }

void *GarminOpen(const char *config, char *err, size_t errlen)
{
    GarminAccount *account = new GarminAccount(garmin::SendWithCurl, [](double seconds, const garmin::KeepGoing &keep_going) {
        for (double left = seconds; left > 0.0 && keep_going(); left -= 0.25)
            std::this_thread::sleep_for(std::chrono::duration<double>(std::min(left, 0.25)));
    });
    if (const openrider::sdk::Status opened = account->Open(config); !opened.Ok()) {
        Fail(err, errlen, opened.error);
        delete account;
        return nullptr;
    }
    return account;
}

void GarminClose(void *handle) { delete static_cast<GarminAccount *>(handle); }

int GarminList(void *handle, or_outing_cb cb, void *user, char *err, size_t errlen)
{
    const auto outings = Account(handle).Outings();
    if (!outings.Ok())
        return Fail(err, errlen, outings.error);
    for (size_t i = 0; i < outings.value.size(); ++i)
        if (cb(user, &outings.value[i], i, outings.value.size()) != 0)
            break;
    return 0;
}

int GarminPoints(void *handle, const char *outing_id, or_point_cb cb, void *user, char *err, size_t errlen)
{
    const auto points = Account(handle).Points(outing_id);
    if (!points.Ok())
        return Fail(err, errlen, points.error);
    for (const or_point &point : points.value)
        if (cb(user, &point) != 0)
            break;
    return 0;
}

int GarminAttributes(void *handle, or_attribute_cb cb, void *user, char *err, size_t errlen)
{
    return Account(handle).WithStore([&](openrider::provider::ProviderStore &store) {
        return openrider::provider::ListAttributes(store, cb, user, err, errlen);
    });
}

int GarminSetEdit(void *handle, const char *outing_id, const char *key, const char *value, char *err, size_t errlen)
{
    return Account(handle).WithStore([&](openrider::provider::ProviderStore &store) {
        return openrider::provider::SetEdit(store, outing_id, key, value, err, errlen);
    });
}

int GarminSync(void *handle, or_sync_cb cb, void *user, char *err, size_t errlen)
{
    const openrider::sdk::Status synced =
        Account(handle).Sync([&](size_t done, size_t total, const std::string &text) {
            return !cb || cb(user, done, total, text.c_str()) == 0;
        });
    return synced.Ok() ? 0 : Fail(err, errlen, synced.error);
}

const or_input_vtable kVtable = {sizeof(or_input_vtable), GarminOpen,       GarminClose,   GarminList,
                                 GarminPoints,            GarminAttributes, GarminSetEdit, GarminSync};

const or_plugin_info kInfo = {OR_PLUGIN_API_VERSION, OR_PLUGIN_API_MINOR, OR_PLUGIN_INPUT, OR_PLUGIN_THREAD_SAFE,
                              "garmin",              "0.1",               &kVtable};

} // namespace

extern "C" OR_PLUGIN_EXPORT const or_plugin_info *openrider_plugin(void)
{
    return &kInfo;
}
