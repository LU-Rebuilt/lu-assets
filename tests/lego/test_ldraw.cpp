#include "lego/ldraw/ldraw.h"
#include "lego/lxfml/lxfml_reader.h"
#include "common/xml/xml_doc.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace lu::assets;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void reject(std::string_view source, std::string_view message) {
    try {
        ldraw_convert(source, {});
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).find(message) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("unexpected conversion");
}
}

int main() try {
    auto xml = ldraw_convert(
        "0 FILE main.ldr\r\n1 4 20 -24 10 0 0 1 0 1 0 -1 0 0 A part.ldr\r\n"
        "0 NOFILE\n0 FILE a PART.ldr\n1 16 10 0 0 1 0 0 0 1 0 0 0 1 3004.DAT\n", {});
    auto model = lxfml_parse(xml_parse(xml));
    require(model.version_major == 5 && model.bricks.size() == 1, "MPD flatten");
    auto& part = model.bricks.at(0).parts.at(0);
    require(part.design_id == 3004 && part.materials == "21", "color inheritance");
    auto t = part.bones.at(0).transform;
    require(t[2] == 1 && t[6] == -1 && std::abs(t[9]-.8) < .0001 &&
            std::abs(t[10]) < .0001 && std::abs(t[11]+.4) < .0001, "rotated pivot");

    auto mapping = R"(<LDrawMapping>
        <Material ldraw="4" lego="24"/>
        <Material ldraw="4" lego="99" type="from_lego"/>
        <Brick ldraw="alias.dat" lego="3005"/>
        <Transformation ldraw="alias.dat" tx="0" ty="0" tz="1.2"
            ax="0" ay="1" az="0" angle="1.5707963267948966"/>
        </LDrawMapping>)";
    auto mapped = lxfml_parse(xml_parse(ldraw_convert(
        "1 4 0 -25 30 1 0 0 0 0 1 0 -1 0 alias.dat", mapping)));
    auto& other = mapped.bricks.at(0).parts.at(0);
    require(other.materials == "24" && other.design_id == 3005, "import mapping");
    auto u = other.bones.at(0).transform;
    require(u[1] == -1 && u[5] == -1 && u[6] == 1 && std::abs(u[10]-2.2) < .0001 &&
            std::abs(u[11]+1.2) < .0001, "pivot rotation and translation");

    int reads = 0;
    auto external = ldraw_convert(
        "1 1 0 0 0 -1 0 0 0 1 0 0 0 1 dir\\a.ldr\n"
        "1 2 0 0 0 1 0 0 0 1 0 0 0 1 dir/a.ldr", {}, [&](std::string_view path) {
            ++reads;
            if (path == "dir/a.ldr") return "1 16 0 0 0 1 0 0 0 1 0 0 0 1 b.ldr";
            require(path == "dir/b.ldr", "relative path");
            return "1 16 0 0 0 1 0 0 0 1 0 0 0 1 3024.dat";
        });
    auto copies = lxfml_parse(xml_parse(external));
    require(reads == 2 && copies.bricks.size() == 2, "external cache");
    require(copies.bricks.at(0).parts.at(0).bones.at(0).transform[0] == -1, "mirror");
    require(copies.bricks.at(1).parts.at(0).materials == "28", "second instance");
    auto tile = lxfml_parse(xml_parse(ldraw_convert("1 4 0 0 0 1 0 0 0 1 0 0 0 1 3069b.dat", {})));
    require(tile.bricks.at(0).parts.at(0).design_id == 3069, "tile variant");
    const auto printed="1 4 0 0 0 1 0 0 0 1 0 0 0 1 3069bp0a.dat";
    reject(printed, "missing part");
    unsigned warnings=0;
    auto warn=[&](std::string_view name,unsigned index) {
        require(name=="3069bp0a.dat" && index==0,"diagnostic identity");
        ++warnings;
    };
    auto bare=ldraw_convert("1 4 0 0 0 1 0 0 0 1 0 0 0 1 3069b.dat",{});
    require(ldraw_convert(printed,{},{},warn)==bare && warnings==1,"plain mould fallback");
    auto table=R"(<LDrawMapping><Decoration ldraw="3069bp0a.dat" lego="3069" decoration="99"
        tx="-0.4" ty="-0.32" tz="0" angle="0"/></LDrawMapping>)";
    require(ldraw_convert(printed,table,{},warn)==bare && warnings==2,"explicit decal record");
    reject("1 4 0 0 0 1 0 0 0 1 0 0 0 1 sub.ldr", "unresolved submodel");
    reject("1 4 1e100 0 0 1 0 0 0 1 0 0 0 1 3024.dat", "overflow");
    reject("1 4 nan 0 0 1 0 0 0 1 0 0 0 1 3024.dat", "invalid number");
    reject("0 FILE a.ldr\n1 4 0 0 0 1 0 0 0 1 0 0 0 1 A.ldr", "cyclic");
    reject("0 FILE a.ldr\n0 FILE A.LDR", "duplicate");
    reject("1 4 0 0 0 1 0 0 0 1 0 0 0 1 ../not.ldr", "unsafe");
    reject("1 4 0 0 0 1 0 0 0 1 0 0 0 1 unknown.dat", "missing part");
    reject("1 16 0 0 0 1 0 0 0 1 0 0 0 1 3005.dat", "unresolved color");
    reject("1 1 0 0 0 0 0 0 0 1 0 0 0 1 3005.dat", "singular");
    reject("3 4 0 0 0 1 2 3 4 5 6", "raw geometry");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
