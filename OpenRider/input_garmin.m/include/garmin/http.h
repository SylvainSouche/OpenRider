/// @file
/// HTTP as the plugin uses it, apart from what carries it: tests answer the
/// requests themselves (module-level utilities).
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace garmin {

/// Asked now and then during something long: false to give it up.
using KeepGoing = std::function<bool()>;

/// A request.
struct HttpRequest {
    bool post = false;                 ///< POST with no body, else GET
    std::string url;                   ///< the whole address
    std::vector<std::string> headers;  ///< "Name: value"
    KeepGoing keep_going;              ///< asked while waiting, if set
};

/// Its answer.
struct HttpResponse {
    long status = 0;             ///< HTTP status; 0 if there was no answer
    std::string body;            ///< the content
    std::string error;           ///< why there was no answer
    double retry_after_s = 0.0;  ///< how long the server asks to wait; 0 if it does not say
};

/// Sends a request and waits for its answer.
using HttpTransport = std::function<HttpResponse(const HttpRequest &)>;

/// Sends `request` with libcurl.
HttpResponse SendWithCurl(const HttpRequest &request);

/// The key may be sent to `base_url`: over HTTPS, or to this very computer.
bool SafeForKey(const std::string &base_url);

} // namespace garmin
