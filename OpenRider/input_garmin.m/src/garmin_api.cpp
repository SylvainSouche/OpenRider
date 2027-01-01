#include "garmin/garmin_api.h"

#include "garmin/archive.h"

#include <cJSON.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

namespace garmin {

namespace {

using openrider::sdk::Result;
using openrider::sdk::Status;

constexpr double kPauseS = 0.5;         // between two requests: Garmin publishes no limit
constexpr double kLongestWaitS = 60.0;  // asked to wait more, the sync gives up
constexpr int kTries = 3;                // of a request Garmin cannot answer for now

const char kTokenPath[] = "/personalapitoken-service/personal-api/personal-api-key/token";

// What went wrong in `response`, for the user.
std::string Problem(const HttpResponse &response)
{
    if (response.status == 0)
        return "cannot reach Garmin: " + response.error;
    if (response.status == 429)
        return "Garmin asks to slow down; try again later";
    return "Garmin answered with an error (HTTP " + std::to_string(response.status) + ")";
}

// Worth asking again in a while.
bool Passing(long status) { return status == 0 || status == 429 || status >= 500; }

// Digits only, as Garmin's activity numbers are.
bool IsNumber(const std::string &id)
{
    for (const char c : id)
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    return !id.empty();
}

std::string Text(const cJSON *item, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(item, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

double Number(const cJSON *item, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(item, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

} // namespace

GarminApi::GarminApi(std::string base_url, HttpTransport transport, Sleep sleep, KeepGoing keep_going)
    : base_url_(std::move(base_url)), transport_(std::move(transport)), sleep_(std::move(sleep)),
      keep_going_(std::move(keep_going))
{
    while (!base_url_.empty() && base_url_.back() == '/')
        base_url_.pop_back();
}

HttpResponse GarminApi::Send(const HttpRequest &request)
{
    for (int tries = 1;; ++tries) {
        if (!first_)
            sleep_(kPauseS, keep_going_);
        first_ = false;
        if (!keep_going_())
            return {0, "", "cancelled", 0.0};
        HttpResponse response = transport_(request);
        const double wait = response.retry_after_s > 0.0 ? response.retry_after_s : 2.0 * tries * tries;
        if (!Passing(response.status) || tries >= kTries || wait > kLongestWaitS)
            return response;
        sleep_(wait, keep_going_);
    }
}

Status GarminApi::Authorize(const std::string &key)
{
    if (!SafeForKey(base_url_))
        return Status::Failure("the key is only sent over HTTPS");
    key_ = key;
    const HttpResponse response = Send({true, base_url_ + kTokenPath, {"Accept: */*", "Authorization: ApiKey " + key}, keep_going_});
    if (response.status == 400 || response.status == 401 || response.status == 403)
        return Status::Failure("Garmin refused the key: it may have expired. Make a new one in Garmin Connect's "
                               "settings (Personal API)");
    if (response.status != 200)
        return Status::Failure(Problem(response));
    token_.clear();
    for (const char c : response.body)  // a JWT, maybe with blanks or quotes round it
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' || c == '=')
            token_ += c;
    return token_.empty() ? Status::Failure("Garmin gave no token for the key") : Status::Success();
}

Result<HttpResponse> GarminApi::Get(const std::string &path, const std::string &accept)
{
    using Answer = Result<HttpResponse>;
    bool renewed = false;
    for (;;) {
        HttpResponse response =
            Send({false, base_url_ + path, {"Accept: " + accept, "Authorization: Bearer " + token_}, keep_going_});
        if (response.status == 200 || response.status == 204 || response.status == 404)
            return Answer::Success(std::move(response));
        if (response.status == 401 && !renewed) {  // the token has expired
            renewed = true;
            if (const Status authorized = Authorize(key_); !authorized.Ok())
                return Answer::Failure(authorized.error);
            continue;
        }
        return Answer::Failure(Problem(response));
    }
}

Result<std::vector<ListedActivity>> GarminApi::List(size_t start, size_t limit)
{
    using Listed = Result<std::vector<ListedActivity>>;
    const Result<HttpResponse> response =
        Get("/activitylist-service/activities/search/activities?start=" + std::to_string(start) +
                "&limit=" + std::to_string(limit),
            "application/json");
    if (!response.Ok())
        return Listed::Failure(response.error);
    cJSON *root = response.value.status == 200 ? cJSON_Parse(response.value.body.c_str()) : nullptr;
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return Listed::Failure("Garmin's list of activities cannot be read");
    }
    std::vector<ListedActivity> activities;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, root)
    {
        char id[32] = "";
        if (const double number = Number(item, "activityId"); number > 0.0)
            std::snprintf(id, sizeof id, "%.0f", number);
        if (!id[0])
            continue;
        char *summary = cJSON_PrintUnformatted(item);
        activities.push_back({id, Text(item, "startTimeLocal"), Text(item, "activityName"),
                              Number(item, "startLatitude"), Number(item, "startLongitude"), summary ? summary : ""});
        cJSON_free(summary);
    }
    cJSON_Delete(root);
    return Listed::Success(std::move(activities));
}

Result<Presence> GarminApi::Ask(const std::string &id)
{
    if (!IsNumber(id))
        return Result<Presence>::Failure("not an activity of Garmin's: " + id);
    const Result<HttpResponse> response = Get("/activity-service/activity/" + id, "application/json");
    if (!response.Ok())
        return Result<Presence>::Failure(response.error);
    return Result<Presence>::Success(response.value.status == 404 ? Presence::Gone : Presence::There);
}

Result<std::string> GarminApi::Download(const std::string &id)
{
    if (!IsNumber(id))
        return Result<std::string>::Failure("not an activity of Garmin's: " + id);
    const Result<HttpResponse> response =
        Get("/download-service/files/activity/" + id,
            "application/zip, application/x-zip-compressed, application/octet-stream");
    if (!response.Ok())
        return Result<std::string>::Failure(response.error);
    if (response.value.status != 200)
        return Result<std::string>::Success("");
    return FitFileOf(response.value.body);
}

} // namespace garmin
