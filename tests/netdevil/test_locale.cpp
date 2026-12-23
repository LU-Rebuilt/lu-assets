#include <gtest/gtest.h>
#include "netdevil/common/locale/locale_file.h"

using namespace lu::assets;

static const std::string kFile = R"(<?xml version="1.0" encoding="UTF-8" ?>
<localization version="1.200000">
    <locales count="3">
        <locale>en_US</locale>
        <locale>de_DE</locale>
        <locale>en_GB</locale>
    </locales>
    <phrases count="2">
        <phrase id="Objects_1_name">
            <translation locale="en_US">A &amp; &apos;b&apos;&#x0A;c</translation>
            <translation locale="de_DE">Ä</translation>
        </phrase>
        <phrase id="UI_X">
            <translation locale="en_GB">only</translation>
        </phrase>
    </phrases>
    <fonts count="1">
        <phrase id="FONTMAP_X">
            <translation locale="en_US">Arial</translation>
        </phrase>
    </fonts>
</localization>
)";

TEST(Locale, Reads) {
    LocaleFile f(kFile);
    EXPECT_EQ(f.languages(), (std::vector<std::string>{"en_US", "de_DE", "en_GB"}));
    EXPECT_EQ(f.text("Objects_1_name"), "A & 'b'\nc");
    EXPECT_EQ(f.text("Objects_1_name", "de_DE"), "Ä");
    EXPECT_FALSE(f.text("UI_X"));
    EXPECT_FALSE(f.text("FONTMAP_X"));
    EXPECT_EQ(f.phrases().size(), 2u);
    EXPECT_THROW(LocaleFile("<other/>"), LocaleError);
    EXPECT_THROW(LocaleFile("<localization"), LocaleError);
}

TEST(Locale, ChangesOnlyWhatIsAsked) {
    for (const bool windows : {false, true}) {
        std::string source = kFile;
        if (windows)
            for (size_t i = 0; (i = source.find('\n', i)) != std::string::npos; i += 2) source.insert(i, "\r");
        LocaleFile f(source);
        f.set("Objects_1_name", "en_US", "x < \"y\"\nz");
        f.set("Objects_1_name", "de_DE", std::nullopt);
        f.set("UI_X", "en_US", "");
        f.set("UI_NEW", "de_DE", "neu");
        const LocaleFile back(f.xml());
        EXPECT_EQ(back.phrases(), f.phrases());
        EXPECT_EQ(back.text("Objects_1_name"), "x < \"y\"\nz");
        EXPECT_FALSE(back.text("Objects_1_name", "de_DE"));
        EXPECT_EQ(back.text("UI_X"), "");
        EXPECT_NE(f.xml().find("<phrases count=\"3\">"), std::string::npos);
        EXPECT_LT(f.xml().find("locale=\"en_US\"></tr"), f.xml().find(">only<"));

        f.set("UI_NEW", "de_DE", std::nullopt);
        f.set("UI_X", "en_US", std::nullopt);
        f.set("Objects_1_name", "de_DE", "Ä");
        f.set("Objects_1_name", "en_US", "A & 'b'\nc");
        EXPECT_EQ(f.xml(), source);
    }
}
