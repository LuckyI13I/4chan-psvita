#include "banner.h"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>

#include "net.h"
#include "vita_threads.h"

namespace {

// s.4cdn.org/image/title/{0..260}.{jpg|png|gif}; vita2d decodes JPEG and PNG
// only, so the two decodable extensions are tried in a random order.
const char *kCachePath = "ux0:/data/banner.cache";
constexpr int kBannerMax = 260;
constexpr int kAttempts = 5;
constexpr int kRetryDelayUs = 8 * 1000 * 1000; // between failed attempts
constexpr std::size_t kMaxBytes = 6u * 1024u * 1024u;
constexpr unsigned long long kRetireFrames = 3; // the GPU reads a texture for a few frames

std::mutex g_mutex;
std::vector<unsigned char> g_ready; // bytes waiting for the render thread
std::atomic<bool> g_stop{false};
bool g_started = false;
pthread_t g_thread{};

vita2d_texture *g_texture = nullptr;
struct Retired {
    vita2d_texture *texture = nullptr;
    unsigned long long frame = 0;
};
std::vector<Retired> g_retired;
unsigned long long g_frame = 0;

bool is_jpeg(const std::vector<unsigned char> &bytes)
{
    return bytes.size() > 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF;
}

bool is_png(const std::vector<unsigned char> &bytes)
{
    return bytes.size() > 4 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' &&
           bytes[3] == 'G';
}

std::vector<unsigned char> read_cache()
{
    std::vector<unsigned char> bytes;
    std::FILE *file = std::fopen(kCachePath, "rb");
    if (!file) {
        return bytes;
    }
    bytes.reserve(256 * 1024);
    unsigned char buffer[16 * 1024];
    std::size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0 && bytes.size() < kMaxBytes) {
        bytes.insert(bytes.end(), buffer, buffer + got);
    }
    std::fclose(file);
    if (!(is_jpeg(bytes) || is_png(bytes))) {
        bytes.clear();
    }
    return bytes;
}

void write_cache(const std::vector<unsigned char> &bytes)
{
    std::FILE *file = std::fopen(kCachePath, "wb");
    if (!file) {
        return;
    }
    std::fwrite(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
}

void publish(std::vector<unsigned char> bytes)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_ready = std::move(bytes);
}

unsigned int rng_next(unsigned int &state)
{
    state = state * 1664525u + 1013904223u; // numerically trivial, plenty for a banner pick
    return state >> 8;
}

void *worker(void *)
{
    // 1. Show the cached banner first: it is instant and needs no network.
    std::vector<unsigned char> cached = read_cache();
    if (!cached.empty()) {
        publish(std::move(cached));
    }

    // 2. Try to replace it with a fresh random banner from the site.
    unsigned int state = static_cast<unsigned int>(sceKernelGetProcessTimeWide() & 0xFFFFFFFFu);
    for (int attempt = 0; attempt < kAttempts && !g_stop; ++attempt) {
        if (attempt > 0) {
            sceKernelDelayThread(kRetryDelayUs);
        }
        const int number = static_cast<int>(rng_next(state) % (kBannerMax + 1));
        const char *extensions[2] = {"jpg", "png"};
        const int offset = static_cast<int>(rng_next(state) & 1u);
        for (int e = 0; e < 2 && !g_stop; ++e) {
            const char *ext = extensions[(e + offset) & 1];
            const std::string url = std::string("https://s.4cdn.org/image/title/") +
                                    std::to_string(number) + "." + ext;
            const HttpResult response = net().get_image(url);
            if (!response.ok || response.body.empty()) {
                continue;
            }
            std::vector<unsigned char> bytes(response.body.begin(), response.body.end());
            if (!is_jpeg(bytes) && !is_png(bytes)) {
                continue; // an error page or a GIF (vita2d has no GIF decoder)
            }
            write_cache(bytes);
            publish(std::move(bytes));
            return nullptr;
        }
    }
    return nullptr;
}

void retire(vita2d_texture *texture)
{
    if (!texture) {
        return;
    }
    g_retired.push_back(Retired{texture, g_frame});
}

void free_retired()
{
    for (std::size_t i = 0; i < g_retired.size();) {
        if (g_retired[i].frame + kRetireFrames <= g_frame) {
            vita2d_free_texture(g_retired[i].texture);
            g_retired.erase(g_retired.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
}

} // namespace

bool banner_start()
{
    if (g_started) {
        return true;
    }
    g_stop = false;
    if (!vita_thread_start(&g_thread, &worker, nullptr, 512 * 1024)) {
        return false;
    }
    g_started = true;
    return true;
}

void banner_stop()
{
    if (g_started) {
        g_stop = true;
        pthread_join(g_thread, nullptr);
        g_started = false;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_ready.clear();
    }
    retire(g_texture);
    g_texture = nullptr;
    free_retired();
    for (Retired &item : g_retired) {
        vita2d_free_texture(item.texture);
    }
    g_retired.clear();
}

void banner_pump()
{
    ++g_frame;
    free_retired();

    std::vector<unsigned char> bytes;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_ready.empty()) {
            return;
        }
        bytes.swap(g_ready);
    }

    vita2d_texture *texture = nullptr;
    if (is_jpeg(bytes)) {
        texture = vita2d_load_JPEG_buffer(bytes.data(), static_cast<unsigned long>(bytes.size()));
    } else if (is_png(bytes)) {
        texture = vita2d_load_PNG_buffer(bytes.data());
    }
    if (!texture) {
        return; // keep whatever is on screen (or nothing)
    }
    vita2d_texture_set_filters(texture, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    retire(g_texture); // may still be referenced by the GPU of the previous frame
    g_texture = texture;
}

vita2d_texture *banner_texture()
{
    return g_texture;
}
