// 4chan JSON API: boards, catalog and single threads.
#pragma once

#include <string>
#include <vector>

#include "html_parser.h"

struct Board {
    std::string board; // "g", "v" ...
    std::string title;
    bool work_safe = false;
    int pages = 1;
};

struct Post {
    int no = 0;
    int resto = 0; // 0 for the opening post
    std::string name;
    std::string tripcode;
    std::string subject;
    std::string comment_html;
    std::vector<TextLine> comment;
    std::string now;
    std::string id;
    std::string capcode;
    int time = 0;
    int replies = 0;
    int images = 0;
    bool has_image = false;
    std::string tim; // file name stem on i.4cdn.org
    std::string ext; // ".jpg", ".png", ".webm"
    std::string filename;
    int thumb_width = 0;
    int thumb_height = 0;
    std::vector<int> backlinks; // ids of posts that quote this one
};

struct Thread {
    std::string board;
    int no = 0;
    std::vector<Post> posts;
};

struct CatalogThread {
    int no = 0;
    std::string subject;
    std::string comment_html;
    std::vector<TextLine> comment;
    std::string now;
    int replies = 0;
    int images = 0;
    bool has_image = false;
    std::string tim;
    std::string ext;
    std::string filename;
    int thumb_width = 0;
    int thumb_height = 0;
};

bool parse_boards_json(const std::string &body, std::vector<Board> &out, std::string *error = nullptr);
bool parse_catalog_json(const std::string &body, std::vector<CatalogThread> &out, std::string *error = nullptr);
bool parse_thread_json(const std::string &body, Thread &out, std::string *error = nullptr);

std::string thumb_url(const std::string &board, const std::string &tim);
std::string image_url(const std::string &board, const std::string &tim, const std::string &ext);

const char *const kApiHost = "https://a.4cdn.org";
const char *const kFileHost = "https://i.4cdn.org";
