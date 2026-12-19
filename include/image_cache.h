// Thumbnail loader. Bytes are downloaded on a worker thread; vita2d textures
// must be created on the render thread, so pump() does that part.
#pragma once

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <vector>

#include <vita2d.h>

class ImageCache {
public:
    ImageCache();
    ~ImageCache();

    bool start();
    void stop();

    // Ask for a thumbnail. Safe to call every frame; duplicates are ignored.
    void request(const std::string &board, const std::string &tim);
    // Ask for the full size picture (image overlay). Only one is kept in memory.
    void request_full(const std::string &board, const std::string &tim, const std::string &ext);

    // Render thread: turn finished downloads into textures.
    void pump();

    vita2d_texture *get(const std::string &board, const std::string &tim);
    vita2d_texture *get_full(const std::string &board, const std::string &tim);

    // Drop all textures (called when the screen changes to free GPU memory).
    void clear();

    // Free textures that were retired a few frames ago (the GPU may still read them
    // for a couple of frames after they were last drawn).
    void shutdown_textures();

    static std::string key_for(const std::string &board, const std::string &tim);
    static std::string full_key_for(const std::string &board, const std::string &tim);

private:
    struct Pending {
        std::string board;
        std::string tim;
        std::string ext;
        bool full = false;
    };

    struct Downloaded {
        std::string key;
        std::string board;
        std::string tim;
        std::vector<unsigned char> data;
        bool ok = false;
        bool full = false;
    };

    static void *thread_entry(void *self);
    void run();

    pthread_t thread_{};
    bool thread_started_ = false;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Pending> queue_;
    std::deque<Downloaded> ready_;
    std::set<std::string> requested_;
    bool stop_ = false;

    struct Entry {
        vita2d_texture *texture = nullptr;
        unsigned long long last_used = 0;
    };
    struct Retired {
        vita2d_texture *texture = nullptr;
        unsigned long long frame = 0;
    };

    void retire(vita2d_texture *texture);
    void evict_if_needed();

    std::map<std::string, Entry> textures_;
    std::deque<Retired> retired_;
    std::string full_key_;
    unsigned long long frame_ = 0;
};
