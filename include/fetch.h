// Background loader: HTTP + JSON parsing never run on the render thread.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

#include "chan_api.h"

enum class FetchKind { Boards, Catalog, Thread };

struct FetchEvent {
    FetchKind kind = FetchKind::Boards;
    std::string board;
    int thread_no = 0;
    bool ok = false;
    bool not_modified = false;
    long status = 0;
    std::string error;

    std::vector<Board> boards;
    std::vector<CatalogThread> catalog;
    Thread thread;
};

class Fetcher {
public:
    Fetcher();
    ~Fetcher();

    bool start();
    void stop();

    void request_boards(bool force = false);
    void request_catalog(const std::string &board, bool force = false);
    // Auto-refresh guard: a thread is re-fetched at most once per 10 s unless force.
    void request_thread(const std::string &board, int thread_no, bool force = false);

    // Non-blocking pop of a finished job. Returns false when the queue is empty.
    bool poll(FetchEvent &event);
    bool busy();

private:
    struct Job {
        FetchKind kind = FetchKind::Boards;
        std::string board;
        int thread_no = 0;
        bool force = false;
    };

    static void *thread_entry(void *self);
    void run();
    void execute(const Job &job);
    void push(FetchEvent &&event);
    static std::string key_of(const Job &job);
    bool queued_or_running(const std::string &key);

    pthread_t thread_{};
    bool thread_started_ = false;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::deque<FetchEvent> events_;
    bool stop_ = false;
    bool in_flight_ = false;
    std::string in_flight_key_;

    // Worker-thread only.
    std::map<std::string, std::string> etags_;          // url -> Last-Modified
    std::map<std::string, std::chrono::steady_clock::time_point> last_fetch_; // key -> time
};
