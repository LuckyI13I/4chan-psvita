// Small HTML reader for 4chan comment bodies (the only HTML the client shows).
// It produces styled text spans and lines; layout and wrapping happen in ui.
#pragma once

#include <string>
#include <vector>

enum class SpanStyle {
    Normal,
    Quote,      // ">>12345" link to another post
    Greentext,  // <span class="quote">...</span>
    Dead,       // <span class="deadlink">...</span>
    Link        // any other <a>
};

struct Span {
    std::string text;
    SpanStyle style = SpanStyle::Normal;
    int quote_no = 0; // target post id when the span is a quote link
};

struct TextLine {
    std::vector<Span> spans;
};

// Handles <br>, <a href="#p123" class="quotelink">, <span class="quote">,
// <span class="deadlink"> and HTML entities. All other tags are dropped.
std::vector<TextLine> parse_comment(const std::string &html);

// Decodes HTML entities in a plain field (subject, file name, ...): &quot; &amp;
// &#039; &lt; &gt; and numeric references. Strings without entities pass through.
std::string html_decode(const std::string &text);
