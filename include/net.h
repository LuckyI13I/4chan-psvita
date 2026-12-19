// HTTPS transport, request rate limiting and the 4chan Pass cookie jar.
#pragma once

#include <chrono>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct HttpResult {
    long status = 0;
    bool network_ok = false;  // transport finished, status may still be an error code
    bool ok = false;          // 2xx
    bool not_modified = false;// 304
    std::string body;
    std::string last_modified;
    std::string error;
};

// Blocks the calling thread until a request is allowed. Shared by every thread,
// so the whole client stays at "1 request per second" by default.
class RateLimiter {
public:
    explicit RateLimiter(int min_interval_ms = 1000);
    void set_min_interval_ms(int ms);
    int min_interval_ms() const;
    void wait();

private:
    mutable std::mutex mutex_;
    std::chrono::steady_clock::time_point last_;
    bool has_last_ = false;
    int interval_ms_ = 1000;
};

struct FormField {
    std::string name;
    std::string value;
    // Non-empty "filename" turns the field into a file upload part.
    std::string filename;
    std::string content_type;
    std::string file_data;
};

struct HttpRequest {
    std::string url;
    std::string if_modified_since;
    std::vector<std::string> extra_headers;
    std::string post_body;       // non-empty -> POST
    std::string content_type;
    std::string user_agent;      // empty -> Net's default client user agent
    int timeout_ms = 20000;
    bool is_image = false;       // thumbnails use their own, faster limiter
};

class Net {
public:
    bool init();
    void shutdown();

    HttpResult perform(const HttpRequest &request);
    HttpResult get(const std::string &url);
    HttpResult get_image(const std::string &url);
    HttpResult get_if_modified(const std::string &url, const std::string &if_modified_since);
    HttpResult post_multipart(const std::string &url,
                              const std::vector<FormField> &fields,
                              const std::vector<std::string> &extra_headers = std::vector<std::string>());

    void set_cookie(const std::string &name, const std::string &value);
    std::string cookie(const std::string &name) const;
    void clear_cookies();
    void set_user_agent(const std::string &user_agent);
    std::string user_agent() const;

    RateLimiter rate;                 // API + posting: 1 request per second
    RateLimiter image_rate{350};      // thumbnails on i.4cdn.org

private:
    void store_cookies(const std::string &set_cookie_header);
    std::string cookie_header() const;

    bool initialized_ = false;
    std::string user_agent_ = "Chan4Vita/0.1 (PS Vita homebrew client)";
    mutable std::mutex cookie_mutex_;
    std::vector<std::pair<std::string, std::string>> cookies_;
};

Net &net();

// Network stack init: sceNet, sceNetCtl and TLS. Call once before any request.
bool net_system_init();
void net_system_shutdown();
