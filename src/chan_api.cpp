#include "chan_api.h"

#include <algorithm>
#include <unordered_map>

#include "json.h"

namespace {

void read_file_fields(const json::Value &value, Post &post)
{
    const json::Value *tim = value.find("tim");
    if (tim && tim->is_number()) {
        post.has_image = true;
        post.tim = std::to_string(tim->as_int64());
        const json::Value *ext = value.find("ext");
        post.ext = ext ? ext->as_string() : std::string(".jpg");
        const json::Value *filename = value.find("filename");
        post.filename = filename ? html_decode(filename->as_string()) : std::string();
        const json::Value *tn_w = value.find("tn_w");
        const json::Value *tn_h = value.find("tn_h");
        post.thumb_width = tn_w ? tn_w->as_int(0) : 0;
        post.thumb_height = tn_h ? tn_h->as_int(0) : 0;
    }
}

Post parse_post(const json::Value &value)
{
    Post post;
    post.no = value.find("no") ? value.find("no")->as_int() : 0;
    post.resto = value.find("resto") ? value.find("resto")->as_int(0) : 0;
    if (const json::Value *v = value.find("name")) post.name = html_decode(v->as_string());
    if (const json::Value *v = value.find("trip")) post.tripcode = v->as_string();
    if (const json::Value *v = value.find("sub")) post.subject = html_decode(v->as_string());
    if (const json::Value *v = value.find("com")) post.comment_html = v->as_string();
    if (const json::Value *v = value.find("now")) post.now = v->as_string();
    if (const json::Value *v = value.find("id")) post.id = v->as_string();
    if (const json::Value *v = value.find("capcode")) post.capcode = html_decode(v->as_string());
    if (const json::Value *v = value.find("time")) post.time = v->as_int(0);
    if (const json::Value *v = value.find("replies")) post.replies = v->as_int(0);
    if (const json::Value *v = value.find("images")) post.images = v->as_int(0);
    read_file_fields(value, post);
    post.comment = parse_comment(post.comment_html);
    return post;
}

} // namespace

bool parse_boards_json(const std::string &body, std::vector<Board> &out, std::string *error)
{
    json::Value root;
    if (!json::parse(body, root, error)) {
        return false;
    }
    const json::Value *boards = root.find("boards");
    if (!boards || !boards->is_array()) {
        if (error) {
            *error = "boards array missing";
        }
        return false;
    }

    out.clear();
    out.reserve(boards->size());
    for (std::size_t i = 0; i < boards->size(); ++i) {
        const json::Value &entry = (*boards)[i];
        Board board;
        if (const json::Value *v = entry.find("board")) board.board = v->as_string();
        if (const json::Value *v = entry.find("title")) board.title = html_decode(v->as_string());
        if (const json::Value *v = entry.find("ws_board")) board.work_safe = v->as_int(0) != 0;
        if (const json::Value *v = entry.find("pages")) board.pages = v->as_int(1);
        if (!board.board.empty()) {
            out.push_back(board);
        }
    }
    return true;
}

bool parse_catalog_json(const std::string &body, std::vector<CatalogThread> &out, std::string *error)
{
    json::Value root;
    if (!json::parse(body, root, error)) {
        return false;
    }
    if (!root.is_array()) {
        if (error) {
            *error = "catalog is not an array";
        }
        return false;
    }

    out.clear();
    for (std::size_t page = 0; page < root.size(); ++page) {
        const json::Value *threads = root[page].find("threads");
        if (!threads || !threads->is_array()) {
            continue;
        }
        for (std::size_t i = 0; i < threads->size(); ++i) {
            const json::Value &entry = (*threads)[i];
            CatalogThread thread;
            if (const json::Value *v = entry.find("no")) thread.no = v->as_int();
            if (const json::Value *v = entry.find("sub")) thread.subject = html_decode(v->as_string());
            if (const json::Value *v = entry.find("com")) thread.comment_html = v->as_string();
            if (const json::Value *v = entry.find("now")) thread.now = v->as_string();
            if (const json::Value *v = entry.find("replies")) thread.replies = v->as_int();
            if (const json::Value *v = entry.find("images")) thread.images = v->as_int();
            if (const json::Value *v = entry.find("tim")) {
                if (v->is_number()) {
                    thread.has_image = true;
                    thread.tim = std::to_string(v->as_int64());
                }
            }
            if (const json::Value *v = entry.find("ext")) thread.ext = v->as_string();
            if (const json::Value *v = entry.find("filename")) thread.filename = html_decode(v->as_string());
            if (const json::Value *v = entry.find("tn_w")) thread.thumb_width = v->as_int();
            if (const json::Value *v = entry.find("tn_h")) thread.thumb_height = v->as_int();
            thread.comment = parse_comment(thread.comment_html);
            if (thread.no != 0) {
                out.push_back(std::move(thread));
            }
        }
    }
    return true;
}

bool parse_thread_json(const std::string &body, Thread &out, std::string *error)
{
    json::Value root;
    if (!json::parse(body, root, error)) {
        return false;
    }
    const json::Value *posts = root.find("posts");
    if (!posts || !posts->is_array()) {
        if (error) {
            *error = "posts array missing";
        }
        return false;
    }

    out.posts.clear();
    out.posts.reserve(posts->size());
    for (std::size_t i = 0; i < posts->size(); ++i) {
        Post post = parse_post((*posts)[i]);
        if (post.no != 0) {
            if (out.no == 0) {
                out.no = post.no;
            }
            out.posts.push_back(std::move(post));
        }
    }
    // Who quotes whom: lets the UI show a "replies" line under each post.
    std::unordered_map<int, std::size_t> index;
    for (std::size_t i = 0; i < out.posts.size(); ++i) {
        index[out.posts[i].no] = i;
    }
    for (const Post &post : out.posts) {
        for (const TextLine &line : post.comment) {
            for (const Span &span : line.spans) {
                if (span.style != SpanStyle::Quote || span.quote_no <= 0 || span.quote_no == post.no) {
                    continue;
                }
                const auto it = index.find(span.quote_no);
                if (it == index.end()) {
                    continue;
                }
                std::vector<int> &list = out.posts[it->second].backlinks;
                if (std::find(list.begin(), list.end(), post.no) == list.end()) {
                    list.push_back(post.no);
                }
            }
        }
    }
    return !out.posts.empty();
}

std::string thumb_url(const std::string &board, const std::string &tim)
{
    // 4chan thumbnails are always JPEG, whatever the original extension is.
    return std::string(kFileHost) + "/" + board + "/" + tim + "s.jpg";
}

std::string image_url(const std::string &board, const std::string &tim, const std::string &ext)
{
    return std::string(kFileHost) + "/" + board + "/" + tim + ext;
}
