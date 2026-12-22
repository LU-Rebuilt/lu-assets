#include "lego/paxml/paxml_reader.h"
#include "lego/paxml/paxml_writer.h"

#include <gtest/gtest.h>

#include <string>

using namespace lu::assets;

TEST(Paxml, ReadsAndWrites) {
    const std::string s =
        "<PAXML versionMajor=\"1\" versionMinor=\"0\"><Bag>\n"
        "<Brick designID=\"30152\" materialID=\"0\" quantity=\"0\"><SubMaterial surfaceID=\"0\" materialID=\"40\"/>"
        "<SubMaterial surfaceID=\"1\" materialID=\"26\"/><Decoration surfaceID=\"2\" decorationID=\"7\"/></Brick>\n"
        "<Brick designID=\"2\" materialID=\"3\" quantity=\"4\"/></Bag></PAXML>";
    auto f = paxml_parse({reinterpret_cast<const uint8_t*>(s.data()), s.size()});
    EXPECT_TRUE(f.unmodeled.empty());
    ASSERT_EQ(f.bags.size(), 1u);
    ASSERT_EQ(f.bags[0].size(), 2u);
    EXPECT_EQ(f.bags[0][0].design_id, 30152);
    EXPECT_EQ(f.bags[0][0].sub_materials[1].material_id, 26);
    EXPECT_EQ(f.bags[0][0].decorations[0].decoration_id, 7);
    EXPECT_EQ(f.bags[0][1].quantity, 4);
    EXPECT_EQ(paxml_parse(paxml_write(f)).bags, f.bags);
    const std::string other = "<LXFML/>";
    EXPECT_THROW(paxml_parse({reinterpret_cast<const uint8_t*>(other.data()), other.size()}), PaxmlError);
}
