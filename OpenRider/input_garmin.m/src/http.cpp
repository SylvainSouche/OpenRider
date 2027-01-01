#include "garmin/http.h"

#include <curl/curl.h>

#include <mutex>

namespace garmin {

namespace {

std::once_flag g_curl_init;

// The largest answer accepted: an activity file is a few MB at most.
constexpr size_t kLargestBody = size_t{256} << 20;

// libcurl write callback: appends to the std::string `user`.
size_t AppendBody(char *data, size_t size, size_t count, void *user)
{
    std::string &body = *static_cast<std::string *>(user);
    if (body.size() + size * count > kLargestBody)
        return 0;
    body.append(data, size * count);
    return size * count;
}

// libcurl progress callback, called about once a second at least: asks the
// request `user` whether to go on.
int AskToGoOn(void *user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    const HttpRequest &request = *static_cast<const HttpRequest *>(user);
    return request.keep_going && !request.keep_going() ? 1 : 0;
}

} // namespace

HttpResponse SendWithCurl(const HttpRequest &request)
{
    std::call_once(g_curl_init, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    HttpResponse response;
    CURL *handle = curl_easy_init();
    if (!handle) {
        response.error = "cannot start libcurl";
        return response;
    }
    curl_slist *headers = nullptr;
    for (const std::string &header : request.headers)
        headers = curl_slist_append(headers, header.c_str());
    curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
    curl_easy_setopt(handle, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
    if (request.post)
        curl_easy_setopt(handle, CURLOPT_COPYPOSTFIELDS, "");
    else  // libcurl does not pass the authorization on to another host
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 100L);  // a stalled transfer, however slow the link
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, AskToGoOn);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &request);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, AppendBody);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response.body);
    const CURLcode code = curl_easy_perform(handle);
    if (code == CURLE_OK) {
        curl_off_t wait = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
        curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &wait);
        response.retry_after_s = static_cast<double>(wait);
    } else {
        response.error = curl_easy_strerror(code);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(handle);
    return response;
}

bool SafeForKey(const std::string &base_url)
{
    if (base_url.compare(0, 8, "https://") == 0)
        return true;
    for (const std::string local : {"http://127.0.0.1", "http://localhost", "http://[::1]"})
        if (base_url.compare(0, local.size(), local) == 0 &&
            (base_url.size() == local.size() || base_url[local.size()] == ':' || base_url[local.size()] == '/'))
            return base_url.find('@') == std::string::npos;
    return false;
}

} // namespace garmin
