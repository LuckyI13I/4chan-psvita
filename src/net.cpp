#include "net.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <thread>

#include <curl/curl.h>

#include "trace.h"

#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/libssl.h>
#include <psp2/sysmodule.h>

namespace {

std::string to_lower(std::string text)
{
    for (char &c : text) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string trim(const std::string &text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return text.substr(begin, end - begin);
}

struct Sink {
    std::string body;
    std::string last_modified;
    std::string set_cookie;
};

std::size_t write_cb(char *ptr, std::size_t size, std::size_t nmemb, void *userdata)
{
    Sink *sink = static_cast<Sink *>(userdata);
    sink->body.append(ptr, size * nmemb);
    return size * nmemb;
}

std::size_t header_cb(char *buffer, std::size_t size, std::size_t nitems, void *userdata)
{
    Sink *sink = static_cast<Sink *>(userdata);
    const std::size_t length = size * nitems;
    std::string line(buffer, length);

    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) {
        return length;
    }
    const std::string name = to_lower(trim(line.substr(0, colon)));
    const std::string value = trim(line.substr(colon + 1));

    if (name == "last-modified") {
        sink->last_modified = value;
    } else if (name == "set-cookie") {
        if (!sink->set_cookie.empty()) {
            sink->set_cookie += '\n';
        }
        sink->set_cookie += value;
    }
    return length;
}

bool ca_bundle_present()
{
    FILE *file = std::fopen("app0:/cacert.pem", "rb");
    if (!file) {
        return false;
    }
    std::fclose(file);
    return true;
}

} // namespace

RateLimiter::RateLimiter(int min_interval_ms) : interval_ms_(min_interval_ms) {}

void RateLimiter::set_min_interval_ms(int ms)
{
    std::lock_guard<std::mutex> lock(mutex_);
    interval_ms_ = ms < 0 ? 0 : ms;
}

int RateLimiter::min_interval_ms() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return interval_ms_;
}

void RateLimiter::wait()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (has_last_ && interval_ms_ > 0) {
        const auto earliest = last_ + std::chrono::milliseconds(interval_ms_);
        if (now < earliest) {
            std::this_thread::sleep_for(earliest - now);
        }
    }
    // Reserve the slot before the request starts, so a slow request does not
    // shorten the pause that follows it.
    last_ = std::chrono::steady_clock::now();
    has_last_ = true;
}

Net &net()
{
    static Net instance;
    return instance;
}

bool net_system_init()
{
    static unsigned int net_pool[512 * 1024 / sizeof(unsigned int)];
    SceNetInitParam param;
    param.memory = net_pool;
    param.size = static_cast<int>(sizeof(net_pool));
    param.flags = 0;
    trace("n0 load net module start");
    const int rc_mod = sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    trace("n0b load net module rc=0x%08X", rc_mod);
    trace("n1 sceNetInit start");
    const int rc_net = sceNetInit(&param);
    trace("n2 sceNetInit rc=%d", rc_net);
    const int rc_ctl = sceNetCtlInit();
    trace("n3 sceNetCtlInit rc=%d", rc_ctl);
    // No sceSslInit here: libcurl uses its own mbedTLS, not the SceSsl module.

    trace("n5 curl_global_init start");
    const CURLcode rc_curl = curl_global_init(CURL_GLOBAL_ALL);
    trace("n6 curl_global_init rc=%d", (int)rc_curl);
    if (rc_curl != CURLE_OK) {
        return false;
    }
    return true;
}

void net_system_shutdown()
{
    curl_global_cleanup();
    sceNetCtlTerm();
    sceNetTerm();
}

bool Net::init()
{
    if (initialized_) {
        return true;
    }
    initialized_ = true;
    return true;
}

void Net::shutdown()
{
    clear_cookies();
    initialized_ = false;
}

void Net::set_cookie(const std::string &name, const std::string &value)
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    for (auto &entry : cookies_) {
        if (entry.first == name) {
            entry.second = value;
            return;
        }
    }
    cookies_.emplace_back(name, value);
}

std::string Net::cookie(const std::string &name) const
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    for (const auto &entry : cookies_) {
        if (entry.first == name) {
            return entry.second;
        }
    }
    return std::string();
}

void Net::clear_cookies()
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    cookies_.clear();
}

void Net::set_user_agent(const std::string &user_agent)
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    user_agent_ = user_agent;
}

std::string Net::user_agent() const
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    return user_agent_;
}

std::string Net::cookie_header() const
{
    std::lock_guard<std::mutex> lock(cookie_mutex_);
    std::string header;
    for (const auto &entry : cookies_) {
        if (entry.second.empty()) {
            continue;
        }
        if (!header.empty()) {
            header += "; ";
        }
        header += entry.first + "=" + entry.second;
    }
    return header;
}

void Net::store_cookies(const std::string &set_cookie_header)
{
    std::size_t pos = 0;
    while (pos < set_cookie_header.size()) {
        std::size_t end = set_cookie_header.find('\n', pos);
        if (end == std::string::npos) {
            end = set_cookie_header.size();
        }
        const std::string line = set_cookie_header.substr(pos, end - pos);
        pos = end + 1;

        // Only the first "name=value" pair describes the cookie; the rest are attributes.
        const std::size_t semicolon = line.find(';');
        const std::string pair = trim(line.substr(0, semicolon));
        const std::size_t equals = pair.find('=');
        if (equals == std::string::npos || equals == 0) {
            continue;
        }
        const std::string name = pair.substr(0, equals);
        const std::string value = pair.substr(equals + 1);
        set_cookie(name, value);
    }
}

HttpResult Net::perform(const HttpRequest &request)
{
    HttpResult result;
    if (!initialized_) {
        result.error = "network not initialized";
        return result;
    }

    // API calls share one slot per second. Thumbnails have their own limiter,
    // otherwise a screen full of images would starve the JSON requests.
    (request.is_image ? image_rate : rate).wait();

    CURL *curl = curl_easy_init();
    if (!curl) {
        result.error = "curl_easy_init failed";
        return result;
    }

    Sink sink;
    struct curl_slist *headers = nullptr;

    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    const std::string fallback_agent = user_agent();
    const std::string &user_agent = request.user_agent.empty() ? fallback_agent : request.user_agent;
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(request.timeout_ms));
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""); // gzip if the server offers it
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);

    // TLS. The CA bundle lives inside the VPK (app0:/cacert.pem). Without it
    // verification cannot work, so the request falls back to an unverified
    // connection; see README before you ship this.
    const bool have_ca = ca_bundle_present();
    if (have_ca) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, "app0:/cacert.pem");
    }
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, have_ca ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, have_ca ? 2L : 0L);

    for (const auto &header : request.extra_headers) {
        headers = curl_slist_append(headers, header.c_str());
    }
    if (!request.if_modified_since.empty()) {
        headers = curl_slist_append(headers, ("If-Modified-Since: " + request.if_modified_since).c_str());
    }
    const std::string cookies = cookie_header();
    if (!cookies.empty()) {
        headers = curl_slist_append(headers, ("Cookie: " + cookies).c_str());
    }
    if (!request.content_type.empty()) {
        headers = curl_slist_append(headers, ("Content-Type: " + request.content_type).c_str());
    }

    if (!request.post_body.empty()) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.post_body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(request.post_body.size()));
    }
    if (headers) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }

    const CURLcode code = curl_easy_perform(curl);

    if (code != CURLE_OK) {
        result.error = curl_easy_strerror(code);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
        result.network_ok = true;
        result.body = std::move(sink.body);
        result.last_modified = sink.last_modified;
        result.not_modified = (result.status == 304);
        result.ok = (result.status >= 200 && result.status < 300);
        if (!result.ok && !result.not_modified) {
            result.error = "HTTP " + std::to_string(result.status);
        }
    }

    if (!sink.set_cookie.empty()) {
        store_cookies(sink.set_cookie);
    }

    if (headers) {
        curl_slist_free_all(headers);
    }
    curl_easy_cleanup(curl);
    return result;
}

HttpResult Net::get(const std::string &url)
{
    HttpRequest request;
    request.url = url;
    return perform(request);
}

HttpResult Net::get_image(const std::string &url)
{
    HttpRequest request;
    request.url = url;
    request.is_image = true;
    request.timeout_ms = 15000;
    return perform(request);
}

HttpResult Net::get_if_modified(const std::string &url, const std::string &if_modified_since)
{
    HttpRequest request;
    request.url = url;
    request.if_modified_since = if_modified_since;
    return perform(request);
}

HttpResult Net::post_multipart(const std::string &url,
                               const std::vector<FormField> &fields,
                               const std::vector<std::string> &extra_headers)
{
    static unsigned int counter = 0;
    const std::string boundary = "----Chan4VitaBoundary" + std::to_string(++counter);

    std::string body;
    for (const auto &field : fields) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + field.name + "\"";
        if (!field.filename.empty()) {
            body += "; filename=\"" + field.filename + "\"\r\n";
            body += "Content-Type: " + (field.content_type.empty() ? "application/octet-stream" : field.content_type);
        }
        body += "\r\n\r\n";
        body += field.filename.empty() ? field.value : field.file_data;
        body += "\r\n";
    }
    body += "--" + boundary + "--\r\n";

    HttpRequest request;
    request.url = url;
    request.post_body = std::move(body);
    request.content_type = "multipart/form-data; boundary=" + boundary;
    request.extra_headers = extra_headers;
    request.timeout_ms = 30000;
    return perform(request);
}
