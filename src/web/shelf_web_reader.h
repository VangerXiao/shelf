#ifndef SHELF_WEB_READER_H
#define SHELF_WEB_READER_H

#include <string>

struct shelf_reader_result {
    std::string title;
    std::string html;
    int script_count = 0;
    int total_nodes = 0;
    bool recommended = false;
    bool extracted = false;
};

/* Analyze an HTML document and optionally extract a clean Material 3
 * Reader Mode HTML representation using Gumbo HTML5 DOM scoring.
 * Never makes network requests (100% on-device). */
shelf_reader_result shelf_web_reader_extract(const std::string & raw_html,
                                             const std::string & base_url,
                                             bool build_reader_html);

#endif /* SHELF_WEB_READER_H */
