#include <openrider/provider/provider_abi.h>

#include <cJSON.h>

#include <cstdio>

namespace openrider::provider {

namespace {

// Hands `message` over the ABI; the value every failing function returns.
int Fail(char *err, size_t errlen, const std::string &message)
{
    if (err && errlen)
        std::snprintf(err, errlen, "%s", message.c_str());
    return 1;
}

} // namespace

std::string ConfigText(const char *config, const char *name)
{
    if (!config || !*config)
        return "";
    cJSON *root = cJSON_Parse(config);
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(root, name);
    const std::string text = cJSON_IsString(member) ? member->valuestring : "";
    cJSON_Delete(root);
    return text;
}

int ListAttributes(ProviderStore &store, or_attribute_cb cb, void *user, char *err, size_t errlen)
{
    const sdk::Result<std::vector<Attribute>> attributes = store.Attributes();
    if (!attributes.Ok())
        return Fail(err, errlen, attributes.error);
    for (const Attribute &a : attributes.value)
        if (cb(user, a.outing_id.c_str(), a.key.c_str(), a.value.c_str()) != 0)
            break;
    return 0;
}

int SetEdit(ProviderStore &store, const char *outing_id, const char *key, const char *value, char *err, size_t errlen)
{
    if (!outing_id || !key)
        return Fail(err, errlen, "missing arguments");
    const sdk::Status status = store.SetEdit(outing_id, key, value);
    return status.Ok() ? 0 : Fail(err, errlen, status.error);
}

} // namespace openrider::provider
