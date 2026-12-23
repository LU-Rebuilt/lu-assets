#include "netdevil/common/locale/locale_file.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cstring>

namespace lu::assets {

static std::string escaped(std::string_view text) {
    std::string out;
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            case '\n': out += "&#x0A;"; break;  // as the original has them
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out += c;
        }
    }
    return out;
}

LocaleFile::LocaleFile(std::string xml) : xml_(std::move(xml)) { index(); }

void LocaleFile::index() {
    pugi::xml_document doc;
    const auto result = doc.load_buffer(xml_.data(), xml_.size(), pugi::parse_default | pugi::parse_ws_pcdata_single, pugi::encoding_utf8);
    if (!result) throw LocaleError(std::string("locale.xml: ") + result.description());
    const auto root = doc.child("localization");
    languages_.clear();
    phrases_.clear();
    for (auto locale : root.child("locales").children("locale")) languages_.emplace_back(locale.text().get());
    if (languages_.empty()) throw LocaleError("locale.xml lists no languages; is it another kind of file?");
    for (auto phrase : root.child("phrases").children("phrase")) {
        auto& texts = phrases_[phrase.attribute("id").value()];
        for (auto t : phrase.children("translation")) texts[t.attribute("locale").value()] = t.text().get();
    }
}

std::optional<std::string> LocaleFile::text(const std::string& id, const std::string& language) const {
    const auto phrase = phrases_.find(id);
    if (phrase == phrases_.end() || languages_.empty()) return {};
    const auto t = phrase->second.find(language.empty() ? languages_.front() : language);
    if (t == phrase->second.end()) return {};
    return t->second;
}

void LocaleFile::set(const std::string& id, const std::string& language, const std::optional<std::string>& text) {
    if (languages_.empty()) throw LocaleError("No locale.xml is loaded.");
    if (text == this->text(id, language)) return;
    constexpr auto npos = std::string::npos;
    const std::string end_of_line = xml_.find("\r\n") != npos ? "\r\n" : "\n";
    const std::string open = "<phrase id=\"" + escaped(id) + "\">", close = "</phrase>";
    const std::string tag = "<translation locale=\"" + escaped(language) + "\">", end = "</translation>";
    const std::string line = "            " + tag + escaped(text.value_or("")) + end + end_of_line;
    auto line_start = [&](size_t at) {
        const size_t n = xml_.rfind('\n', at);
        return n == npos ? size_t{0} : n + 1;
    };
    auto erase_lines = [&](size_t from, size_t last) {
        from = line_start(from);
        const size_t n = xml_.find('\n', last);
        xml_.erase(from, n == npos ? npos : n + 1 - from);
    };
    auto count = [&](int change) {  // <phrases count="24701">
        const char* start = "<phrases count=\"";
        const size_t at = xml_.find(start);
        if (at == npos) return;
        const size_t from = at + std::strlen(start), to = xml_.find('"', from);
        xml_.replace(from, to - from, std::to_string(std::atoi(xml_.c_str() + from) + change));
    };

    const size_t start = xml_.find(open);
    if (start == npos) {
        const size_t list_end = xml_.find("</phrases>");
        if (list_end == npos) throw LocaleError("locale.xml has no list of phrases.");
        xml_.insert(line_start(list_end), "        " + open + end_of_line + line + "        " + close + end_of_line);
        count(1);
    } else {
        const size_t stop = xml_.find(close, start), at = xml_.find(tag, start);
        if (stop == npos) throw LocaleError("locale.xml: phrase " + id + " does not end.");
        if (at != npos && at < stop) {
            const size_t from = at + tag.size(), to = xml_.find(end, from);
            if (text) {
                xml_.replace(from, to - from, escaped(*text));
            } else {
                erase_lines(at, to);
                if (phrases_[id].size() == 1) {
                    erase_lines(start, xml_.find(close, start));
                    count(-1);
                }
            }
        } else {
            // In the order of the list of languages
            size_t before = line_start(stop);
            for (auto l = std::find(languages_.begin(), languages_.end(), language); l != languages_.end() && ++l != languages_.end();) {
                const size_t next = xml_.find("<translation locale=\"" + escaped(*l) + "\">", start);
                if (next == npos || next >= stop) continue;
                before = line_start(next);
                break;
            }
            xml_.insert(before, line);
        }
    }
    if (text) {
        phrases_[id][language] = *text;
    } else {
        phrases_[id].erase(language);
        if (phrases_[id].empty()) phrases_.erase(id);
    }
}

} // namespace lu::assets
