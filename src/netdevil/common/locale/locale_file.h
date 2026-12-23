#pragma once
// locale_file.h — the client's locale.xml: every text the game shows, by phrase ID
// ("Objects_1727_name") and language.
//
// Texts are changed in the file's own bytes, so everything else in it stays as it is, and a
// change that is taken back gives the same bytes again. All texts are UTF-8.

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lu::assets {

struct LocaleError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class LocaleFile {
public:
    LocaleFile() = default;
    // Throws LocaleError if it is not a locale.xml.
    explicit LocaleFile(std::string xml);

    // As listed at the start of the file: en_US first in LU's.
    const std::vector<std::string>& languages() const { return languages_; }
    // nullopt: there is no such text. language: empty = the first one.
    std::optional<std::string> text(const std::string& id, const std::string& language = {}) const;
    // Phrase IDs with their texts by language. The font names at the end of the file
    // (<fonts>) are not among them.
    const std::map<std::string, std::map<std::string, std::string>>& phrases() const { return phrases_; }

    // Change or add one text; nullopt takes it out, and the phrase with the last one.
    void set(const std::string& id, const std::string& language, const std::optional<std::string>& text);

    const std::string& xml() const { return xml_; }

private:
    void index();

    std::string xml_;
    std::vector<std::string> languages_;
    std::map<std::string, std::map<std::string, std::string>> phrases_;
};

} // namespace lu::assets
