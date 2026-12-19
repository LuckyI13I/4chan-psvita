#include "image_cache.h"

#include <algorithm>
#include <utility>

#include <psp2/gxm.h>

#include "chan_api.h"
#include "net.h"
#include "trace.h"
#include "vita_threads.h"

namespace {

constexpr std::size_t kMaxTextures = 96;        // ~64 KB each, thumbnails are at most 125x125
constexpr std::size_t kMaxQueue = 24;           // only what is (or just was) on screen
constexpr int kDecodesPerFrame = 2;             // JPEG decode happens on the render thread
constexpr unsigned long long kRetireFrames = 4; // GPU still reads a texture for a few frames

} // namespace

ImageCache::ImageCache() = default;

ImageCache::~ImageCache()
{
    // Do not free textures here: globals are destroyed after vita2d_fini().
    stop();
}

bool ImageCache::start()
{
    if (thread_started_) {
        return true;
    }
    stop_ = false;
    if (!vita_thread_start(&thread_, &ImageCache::thread_entry, this, 512 * 1024)) {
        return false;
    }
    thread_started_ = true;
    return true;
}

void ImageCache::stop()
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

    std::lock_guard<std::mutex> lock(mutex_);
    requested_.clear();
    queue_.clear();
}

std::string ImageCache::key_for(const std::string &board, const std::string &tim)
{
    return board + "/" + tim;
}

std::string ImageCache::full_key_for(const std::string &board, const std::string &tim)
{
    return board + "/" + tim + "@full";
}

void ImageCache::request_full(const std::string &board, const std::string &tim, const std::string &ext)
{
    if (board.empty() || tim.empty() || ext.empty()) {
        return;
    }
    const std::string key = full_key_for(board, tim);

    std::lock_guard<std::mutex> lock(mutex_);
    if (textures_.find(key) != textures_.end() || requested_.find(key) != requested_.end()) {
        return;
    }
    requested_.insert(key);
    Pending pending;
    pending.board = board;
    pending.tim = tim;
    pending.ext = ext;
    pending.full = true;
    queue_.push_back(std::move(pending));
    wake_.notify_one();
}

void ImageCache::request(const std::string &board, const std::string &tim)
{
    if (board.empty() || tim.empty()) {
        return;
    }
    const std::string key = key_for(board, tim);

    std::lock_guard<std::mutex> lock(mutex_);
    if (textures_.find(key) != textures_.end() || requested_.find(key) != requested_.end()) {
        return;
    }
    // The queue is served newest-first, so what the user scrolled to last loads first.
    // Old entries that fell off the screen are dropped and can be requested again later.
    while (queue_.size() >= kMaxQueue) {
        requested_.erase(key_for(queue_.front().board, queue_.front().tim));
        queue_.pop_front();
    }
    requested_.insert(key);
    Pending pending;
    pending.board = board;
    pending.tim = tim;
    queue_.push_back(std::move(pending));
    wake_.notify_one();
}

void *ImageCache::thread_entry(void *self)
{
    static_cast<ImageCache *>(self)->run();
    return nullptr;
}

void ImageCache::run()
{
    for (;;) {
        Pending pending;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this]() { return stop_ || !queue_.empty(); });
            if (stop_) {
                return;
            }
            pending = std::move(queue_.back());
            queue_.pop_back();
        }

        Downloaded result;
        result.key = pending.full ? full_key_for(pending.board, pending.tim)
                                  : key_for(pending.board, pending.tim);
        result.board = pending.board;
        result.tim = pending.tim;
        result.full = pending.full;

        const std::string url = pending.full ? image_url(pending.board, pending.tim, pending.ext)
                                             : thumb_url(pending.board, pending.tim);
        const HttpResult response = net().get_image(url);
        if (response.ok && !response.body.empty()) {
            result.ok = true;
            result.data.assign(response.body.begin(), response.body.end());
        }

        std::lock_guard<std::mutex> lock(mutex_);
        // clear() may have run while we were downloading: ignore stale results.
        if (requested_.find(result.key) != requested_.end()) {
            ready_.push_back(std::move(result));
        }
    }
}

void ImageCache::retire(vita2d_texture *texture)
{
    if (!texture) {
        return;
    }
    Retired item;
    item.texture = texture;
    item.frame = frame_;
    retired_.push_back(item);
}

void ImageCache::evict_if_needed()
{
    while (textures_.size() > kMaxTextures) {
        auto oldest = textures_.end();
        for (auto it = textures_.begin(); it != textures_.end(); ++it) {
            if (oldest == textures_.end() || it->second.last_used < oldest->second.last_used) {
                oldest = it;
            }
        }
        if (oldest == textures_.end() || oldest->second.last_used + 2 >= frame_) {
            break; // everything is on screen right now
        }
        retire(oldest->second.texture);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            requested_.erase(oldest->first); // may be requested again when it scrolls back
        }
        textures_.erase(oldest);
    }
}

void ImageCache::pump()
{
    ++frame_;

    // Free textures only after the GPU has surely finished with them.
    while (!retired_.empty() && retired_.front().frame + kRetireFrames <= frame_) {
        vita2d_free_texture(retired_.front().texture);
        retired_.pop_front();
    }

    std::deque<Downloaded> finished;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (int i = 0; i < kDecodesPerFrame && !ready_.empty(); ++i) {
            finished.push_back(std::move(ready_.front()));
            ready_.pop_front();
        }
    }

    for (auto &item : finished) {
        if (!item.ok) {
            continue; // stays in requested_, so a broken thumbnail is not retried every frame
        }
        // Thumbnails are JPEG, so this is the only decoder we need.
        vita2d_texture *texture = vita2d_load_JPEG_buffer(item.data.data(),
                                                          static_cast<unsigned long>(item.data.size()));
        if (!texture) {
            continue;
        }
        vita2d_texture_set_filters(texture, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        Entry entry;
        entry.texture = texture;
        entry.last_used = frame_;
        const auto old = textures_.find(item.key);
        if (old != textures_.end()) {
            retire(old->second.texture);
        }
        if (item.full) {
            // Keep a single full size picture: they are a few MB each.
            if (!full_key_.empty() && full_key_ != item.key) {
                const auto previous = textures_.find(full_key_);
                if (previous != textures_.end()) {
                    retire(previous->second.texture);
                    textures_.erase(previous);
                }
            }
            full_key_ = item.key;
        }
        textures_[item.key] = entry;
    }
    evict_if_needed();
}

vita2d_texture *ImageCache::get(const std::string &board, const std::string &tim)
{
    const auto it = textures_.find(key_for(board, tim));
    if (it == textures_.end()) {
        return nullptr;
    }
    it->second.last_used = frame_;
    return it->second.texture;
}

vita2d_texture *ImageCache::get_full(const std::string &board, const std::string &tim)
{
    const auto it = textures_.find(full_key_for(board, tim));
    if (it == textures_.end()) {
        return nullptr;
    }
    it->second.last_used = frame_;
    return it->second.texture;
}

void ImageCache::clear()
{
    for (auto &entry : textures_) {
        retire(entry.second.texture);
    }
    textures_.clear();
    full_key_.clear();

    std::lock_guard<std::mutex> lock(mutex_);
    requested_.clear();
    queue_.clear();
    ready_.clear();
}

void ImageCache::shutdown_textures()
{
    for (auto &entry : textures_) {
        if (entry.second.texture) {
            vita2d_free_texture(entry.second.texture);
        }
    }
    textures_.clear();
    for (auto &item : retired_) {
        vita2d_free_texture(item.texture);
    }
    retired_.clear();
}
