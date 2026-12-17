#include "common/xml/xml_doc.h"

#include <gtest/gtest.h>

using namespace lu::assets;

TEST(XmlDoc, WriteGivesBackTheSameBytes) {
    const std::string src =
        "\xEF\xBB\xBF<?xml version=\"1.0\" ?>\r\n<!-- c -->\r\n<!DOCTYPE a [<!ENTITY x \"y\">]>\n"
        "<a  x = 'v&amp;1'\ty=\"2\" >\r\n\t<b/>  <c k=\"\" />text &lt;<![CDATA[<raw>]]></a >\n";
    auto doc = xml_parse(src);
    EXPECT_EQ(xml_write(doc), src);
    const XmlNode* a = doc.root();
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->name, "a");
    EXPECT_EQ(a->attr_value("x"), "v&1");
    EXPECT_EQ(a->attr("x")->eq, " = ");
    EXPECT_EQ(a->attr("x")->quote, '\'');
    EXPECT_EQ(a->elements().size(), 2u);
    EXPECT_TRUE(a->child("b")->self_closing);
    EXPECT_EQ(a->child("c")->tag_tail, " ");
    EXPECT_EQ(a->end_tail, " ");
}

TEST(XmlDoc, EditKeepsTheRest) {
    auto doc = xml_parse(std::string_view("<a x=\"1\"  y='2'/>"));
    doc.root()->attr("y")->set_value("<3'");
    EXPECT_EQ(xml_write(doc), "<a x=\"1\"  y='&lt;3&apos;'/>");
}

TEST(XmlDoc, DecodesEntities) {
    EXPECT_EQ(xml_decode("&lt;&gt;&amp;&quot;&apos;&#65;&#x42;&#x20AC;&bogus;"),
              "<>&\"'AB\xE2\x82\xAC&bogus;");
}

TEST(XmlDoc, RejectsBrokenStructure) {
    EXPECT_THROW(xml_parse(std::string_view("<a><b></a>")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("<a>")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("<a x=1/>")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("<a x=\"1/>")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("<a/><b/>")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("<a/>junk")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("")), XmlError);
    EXPECT_THROW(xml_parse(std::string_view("\xFF\xFE<\0a\0/\0>\0", 10)), XmlError);
}
