/// @file
/// Garmin's Personal API: the user's own activities, read-only.
#pragma once

#include "garmin/http.h"

#include <openrider/sdk/result.h>

#include <functional>
#include <string>
#include <vector>

namespace garmin {

/// An activity as Garmin lists it.
struct ListedActivity {
    std::string id;           ///< Garmin's number for it
    std::string start_local;  ///< "YYYY-MM-DD HH:MM:SS"
    std::string name;         ///< its name
    double lat = 0.0;         ///< where it starts, NaN if unknown
    double lon = 0.0;         ///< where it starts, NaN if unknown
    std::string summary;      ///< all Garmin says of it, as JSON
};

/// Garmin's answer about one activity.
enum class Presence {
    There,  ///< Garmin has it
    Gone,   ///< Garmin does not have it
};

// @impl 0f87-6b36-9e83-47e1
/// The requests a sync makes, with what surrounds them: the user's key
/// exchanged for a token kept in memory only, a pause between two requests,
/// new tries when Garmin is briefly unavailable. No message holds the key,
/// the token or what Garmin answered.
class GarminApi {
public:
    /// Pauses for a number of seconds, or until told to give up.
    using Sleep = std::function<void(double, const KeepGoing &)>;

    /// @param base_url Garmin's address
    /// @param transport carries the requests
    /// @param sleep pauses between them
    /// @param keep_going asked during requests and pauses
    GarminApi(std::string base_url, HttpTransport transport, Sleep sleep, KeepGoing keep_going);

    /// Exchanges the user's `key` for a token.
    openrider::sdk::Status Authorize(const std::string &key);

    /// The activities from the `start`-th most recent, `limit` at most.
    openrider::sdk::Result<std::vector<ListedActivity>> List(size_t start, size_t limit);

    /// Whether Garmin still has activity `id`.
    openrider::sdk::Result<Presence> Ask(const std::string &id);

    /// The original FIT file of activity `id`; "" if it has none.
    openrider::sdk::Result<std::string> Download(const std::string &id);

private:
    /// Gets `path`, trying again as needed. Succeeds on 200, and on the 204
    /// and 404 that say there is nothing there.
    openrider::sdk::Result<HttpResponse> Get(const std::string &path, const std::string &accept);

    /// Sends `request` after the pause due, and again while Garmin is
    /// briefly unavailable. No answer once told to give up.
    HttpResponse Send(const HttpRequest &request);

    std::string base_url_;     ///< Garmin's address, no "/" at the end
    HttpTransport transport_;  ///< carries the requests
    Sleep sleep_;              ///< pauses
    KeepGoing keep_going_;     ///< the user did not cancel
    std::string key_;          ///< the user's key
    std::string token_;        ///< the token it was exchanged for
    bool first_ = true;        ///< no request sent yet: no pause due
};

} // namespace garmin
