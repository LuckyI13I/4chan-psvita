#include "html_parser.h"

#include <cctype>
#include <cstdlib>

#include "json.h" // append_utf8

namespace {

std::string lower(const std::string &text)
{
    std::string out = text;
    for (char &c : out) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

void decode_entities(const std::string &in, std::string &out)
{
    out.clear();
    out.reserve(in.size());

    for (std::size_t i = 0; i < in.size();) {
        if (in[i] != '&') {
            out.push_back(in[i++]);
            continue;
        }
        const std::size_t semi = in.find(';', i);
        if (semi == std::string::npos || semi - i > 10) {
            out.push_back('&');
            ++i;
            continue;
        }
        const std::string entity = in.substr(i + 1, semi - i - 1);
        if (entity == "amp") {
            out.push_back('&');
        } else if (entity == "lt") {
            out.push_back('<');
        } else if (entity == "gt") {
            out.push_back('>');
        } else if (entity == "quot") {
            out.push_back('"');
        } else if (entity == "apos") {
            out.push_back('\'');
        } else if (!entity.empty() && entity[0] == '#') {
            unsigned int codepoint = 0;
            if (entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X')) {
                codepoint = static_cast<unsigned int>(std::strtoul(entity.c_str() + 2, nullptr, 16));
            } else {
                codepoint = static_cast<unsigned int>(std::strtoul(entity.c_str() + 1, nullptr, 10));
            }
            json::append_utf8(out, codepoint == 0 ? '?' : codepoint);
        } else {
            out.append(in, i, semi - i + 1);
        }
        i = semi + 1;
    }
}

// Reads attribute value from the inside of a tag: name="value" or name=value.
std::string attribute(const std::string &tag, const std::string &name)
{
    const std::string low = lower(tag);
    std::size_t pos = 0;
    while ((pos = low.find(name + "=", pos)) != std::string::npos) {
        // Avoid matching e.g. "data-class" for "class".
        if (pos > 0 && (std::isalnum(static_cast<unsigned char>(low[pos - 1])) || low[pos - 1] == '-')) {
            pos += name.size() + 1;
            continue;
        }
        pos += name.size() + 1;
        if (pos >= tag.size()) {
            return std::string();
        }
        const char quote = tag[pos];
        if (quote == '"' || quote == '\'') {
            const std::size_t end = tag.find(quote, pos + 1);
            if (end == std::string::npos) {
                return tag.substr(pos + 1);
            }
            return tag.substr(pos + 1, end - pos - 1);
        }
        const std::size_t end = tag.find_first_of(" \t>", pos);
        return tag.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    }
    return std::string();
}

int quote_number(const std::string &href)
{
    const std::size_t hash = href.find("#p");
    if (hash == std::string::npos) {
        return 0;
    }
    return std::atoi(href.c_str() + hash + 2);
}

} // namespace

std::vector<TextLine> parse_comment(const std::string &html)
{
    std::vector<TextLine> lines;
    TextLine line;
    SpanStyle span_style = SpanStyle::Normal; // from <span class="quote|deadlink">
    SpanStyle link_style = SpanStyle::Normal; // from <a>
    int target = 0;

    // Every <br> ends a line, including empty ones, so paragraphs keep their gaps.
    auto end_line = [&]() {
        lines.push_back(line);
        line.spans.clear();
    };
    auto current_style = [&]() { return link_style != SpanStyle::Normal ? link_style : span_style; };

    auto append = [&](const std::string &text, SpanStyle style_arg, int quote_no) {
        if (text.empty()) {
            return;
        }
        // Literal newlines inside the comment text must start a new line just
        // like <br>. Letting them reach the renderer made it advance the
        // baseline in the middle of a wrapped line, so the next line was drawn
        // on top of the previous one.
        std::size_t start = 0;
        for (std::size_t i = 0; i <= text.size(); ++i) {
            const bool at_end = i == text.size();
            if (!at_end && text[i] != '\n' && text[i] != '\r') {
                continue;
            }
            const std::string piece = text.substr(start, i - start);
            if (!piece.empty()) {
                if (!line.spans.empty() && line.spans.back().style == style_arg &&
                    line.spans.back().quote_no == quote_no) {
                    line.spans.back().text += piece;
                } else {
                    Span span;
                    span.text = piece;
                    span.style = style_arg;
                    span.quote_no = quote_no;
                    line.spans.push_back(span);
                }
            }
            if (!at_end) {
                if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                    ++i; // \r\n counts as one break
                }
                end_line();
                start = i + 1;
            }
        }
    };

    std::size_t i = 0;
    while (i < html.size()) {
        if (html[i] != '<') {
            std::size_t next = html.find('<', i);
            if (next == std::string::npos) {
                next = html.size();
            }
            std::string text;
            decode_entities(html.substr(i, next - i), text);
            append(text, current_style(), target);
            i = next;
            continue;
        }

        const std::size_t close = html.find('>', i + 1);
        if (close == std::string::npos) {
            std::string text;
            decode_entities(html.substr(i), text);
            append(text, current_style(), target);
            break;
        }
        const std::string tag = html.substr(i + 1, close - i - 1);
        i = close + 1;

        const bool closing = !tag.empty() && tag[0] == '/';
        const std::string body = closing ? tag.substr(1) : tag;

        std::string name;
        for (char c : body) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '>' || c == '/') {
                break;
            }
            name.push_back(char(std::tolower(static_cast<unsigned char>(c))));
        }

        if (name == "br") {
            end_line();
        } else if (name == "a") {
            if (closing) {
                link_style = SpanStyle::Normal;
                target = 0;
            } else {
                const std::string href = attribute(body, "href");
                const std::string cls = attribute(body, "class");
                if (href.find("#p") != std::string::npos || cls.find("quotelink") != std::string::npos) {
                    link_style = SpanStyle::Quote;
                    target = quote_number(href);
                } else {
                    link_style = SpanStyle::Link;
                }
            }
        } else if (name == "span") {
            if (closing) {
                span_style = SpanStyle::Normal;
            } else {
                const std::string cls = attribute(body, "class");
                if (cls.find("deadlink") != std::string::npos) {
                    span_style = SpanStyle::Dead;
                } else if (cls.find("quote") != std::string::npos) {
                    span_style = SpanStyle::Greentext;
                } else {
                    span_style = SpanStyle::Normal;
                }
            }
        }
        // Other tags (wbr, img, video, pre...) are dropped.
    }

    if (!line.spans.empty()) {
        lines.push_back(line);
    }
    while (!lines.empty() && lines.back().spans.empty()) {
        lines.pop_back(); // no trailing blank lines
    }
    return lines;
}

std::string html_decode(const std::string &text)
{
    if (text.find('&') == std::string::npos) {
        return text; // the common case: nothing to decode
    }
    std::string out;
    decode_entities(text, out);
    return out;
}
