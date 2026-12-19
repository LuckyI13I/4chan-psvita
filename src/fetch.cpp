#include "fetch.h"

#include "net.h"
#include "trace.h"
#include "vita_threads.h"

namespace {

constexpr int kThreadRefreshSeconds = 10;

std::string job_key(const std::string &board, int thread_no)
{
    return board + "#" + std::to_string(thread_no);
}

} // namespace

Fetcher::Fetcher() = default;

Fetcher::~Fetcher()
{
    stop();
}

bool Fetcher::start()
{
    if (thread_started_) {
        return true;
    }
    stop_ = false;
    if (!vita_thread_start(&thread_, &Fetcher::thread_entry, this, 1024 * 1024)) {
        return false;
    }
    thread_started_ = true;
    return true;
}

void Fetcher::stop()
{
    if (!thread_started_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    pthread_join(thread_, nullptr);
    thread_started_ = false;
}

void *Fetcher::thread_entry(void *self)
{
    static_cast<Fetcher *>(self)->run();
    return nullptr;
}

void Fetcher::run()
{
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this]() { return stop_ || !jobs_.empty(); });
            if (stop_) {
                return;
            }
            job = jobs_.front();
            jobs_.pop_front();
            in_flight_ = true;
            in_flight_key_ = key_of(job);
        }

        execute(job);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            in_flight_ = false;
            in_flight_key_.clear();
            last_fetch_[key_of(job)] = std::chrono::steady_clock::now();
        }
    }
}

std::string Fetcher::key_of(const Job &job)
{
    switch (job.kind) {
    case FetchKind::Boards: return "boards";
    case FetchKind::Catalog: return "catalog:" + job.board;
    case FetchKind::Thread: return job_key(job.board, job.thread_no);
    }
    return std::string();
}

bool Fetcher::queued_or_running(const std::string &key)
{
    if (in_flight_ && in_flight_key_ == key) {
        return true;
    }
    for (const Job &job : jobs_) {
        if (key_of(job) == key) {
            return true;
        }
    }
    return false;
}

void Fetcher::request_boards(bool force)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!force && queued_or_running("boards")) {
        return;
    }
    Job job;
    job.kind = FetchKind::Boards;
    job.force = force;
    jobs_.push_back(job);
    wake_.notify_one();
}

void Fetcher::request_catalog(const std::string &board, bool force)
{
    if (board.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!force && queued_or_running("catalog:" + board)) {
        return;
    }
    Job job;
    job.kind = FetchKind::Catalog;
    job.board = board;
    job.force = force;
    jobs_.push_back(job);
    wake_.notify_one();
}

void Fetcher::request_thread(const std::string &board, int thread_no, bool force)
{
    if (board.empty() || thread_no <= 0) {
        return;
    }
    const std::string key = job_key(board, thread_no);
    std::lock_guard<std::mutex> lock(mutex_);

    if (!force) {
        if (queued_or_running(key)) {
            return;
        }
        const auto it = last_fetch_.find(key);
        if (it != last_fetch_.end() &&
            std::chrono::steady_clock::now() - it->second < std::chrono::seconds(kThreadRefreshSeconds)) {
            return; // auto-refresh is allowed at most every 10 seconds
        }
    }
    Job job;
    job.kind = FetchKind::Thread;
    job.board = board;
    job.thread_no = thread_no;
    job.force = force;
    jobs_.push_back(job);
    wake_.notify_one();
}

bool Fetcher::poll(FetchEvent &event)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.empty()) {
        return false;
    }
    event = std::move(events_.front());
    events_.pop_front();
    return true;
}

bool Fetcher::busy()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return in_flight_ || !jobs_.empty();
}

void Fetcher::push(FetchEvent &&event)
{
    std::lock_guard<std::mutex> lock(mutex_);
    events_.push_back(std::move(event));
}

void Fetcher::execute(const Job &job)
{
    FetchEvent event;
    event.kind = job.kind;
    event.board = job.board;
    event.thread_no = job.thread_no;

    std::string url;
    std::string cache_key;
    if (job.kind == FetchKind::Boards) {
        url = std::string(kApiHost) + "/boards.json";
        cache_key = "boards";
    } else if (job.kind == FetchKind::Catalog) {
        url = std::string(kApiHost) + "/" + job.board + "/catalog.json";
        cache_key = "catalog:" + job.board;
    } else {
        url = std::string(kApiHost) + "/" + job.board + "/thread/" + std::to_string(job.thread_no) + ".json";
        cache_key = "thread:" + job_key(job.board, job.thread_no);
    }

    // A forced job (screen was just opened, or the user pressed refresh) starts from an
    // empty screen, so it needs a full body. Only the background auto-refresh may get 304.
    std::string if_modified_since;
    if (!job.force) {
        const auto cached = etags_.find(cache_key);
        if (cached != etags_.end()) {
            if_modified_since = cached->second;
        }
    }

    trace("fetch %s", url.c_str());
    HttpResult response = net().get_if_modified(url, if_modified_since);
    trace("fetch done status %ld", response.status);
    event.status = response.status;
    event.not_modified = response.not_modified;

    if (!response.network_ok) {
        event.error = response.error.empty() ? "network error" : response.error;
        push(std::move(event));
        return;
    }
    if (response.not_modified) {
        event.ok = true;
        push(std::move(event));
        return;
    }
    if (!response.ok) {
        event.error = response.error.empty() ? "HTTP error" : response.error;
        push(std::move(event));
        return;
    }
    if (!response.last_modified.empty()) {
        etags_[cache_key] = response.last_modified;
    }

    std::string parse_error;
    bool parsed = false;
    switch (job.kind) {
    case FetchKind::Boards:
        parsed = parse_boards_json(response.body, event.boards, &parse_error);
        break;
    case FetchKind::Catalog:
        parsed = parse_catalog_json(response.body, event.catalog, &parse_error);
        break;
    case FetchKind::Thread:
        event.thread.board = job.board;
        parsed = parse_thread_json(response.body, event.thread, &parse_error);
        break;
    }

    event.ok = parsed;
    if (!parsed) {
        event.error = parse_error.empty() ? "could not parse the response" : parse_error;
        event.boards.clear();
        event.catalog.clear();
        event.thread.posts.clear();
    }
    push(std::move(event));
}
