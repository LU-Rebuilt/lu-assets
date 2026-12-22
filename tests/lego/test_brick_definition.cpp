#include "lego/brick_assembly/brick_definition.h"
#include <cmath>
#include <stdexcept>
#include <string_view>

using namespace lu::assets;
namespace {
std::span<const uint8_t> bytes(std::string_view s) {
    return {reinterpret_cast<const uint8_t*>(s.data()),s.size()};
}
void require(bool test) { if (!test) throw std::runtime_error("brick definition regression"); }
}
int main() {
    auto xml=bytes(R"(<LEGOPrimitive>
        <Collision><Box sX="1" sY="2" sZ="3" angle="90" az="1" tx="5"/>
        <Sphere radius="0.5" ty="1"/></Collision>
        <Connectivity><Axel type="6" length="2" angle="90" az="1"/>
        <Custom2DField type="23" width="1">0,1</Custom2DField></Connectivity>
        <Bounding><Box sX="9"/></Bounding></LEGOPrimitive>)");
    auto shapes=brick_colliders(xml);
    require(shapes.size()==2 && shapes[0].half_extents[2]==3 && shapes[1].radius==.5f);
    LxfmlBone bone;
    bone.has_transformation=false; bone.angle=90; bone.ay=0; bone.az=2; bone.tx=1;
    auto combined=bone_transform(bone).compose(shapes[0].frame);
    auto p=combined.point({1,0,0});
    require(std::abs(p[0])<1e-5f && std::abs(p[1]-5)<1e-5f);
    auto sites=brick_connectors(xml);
    require(sites.size()==3 && sites[0].axis[0]<-.99f && sites[2].position[0]==.4f && sites[2].code==1);
    auto places=brick_connectors(bytes(R"(<LEGOPrimitive><Connectivity>
        <Custom2DField type="22" width="19">4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,29,0,1,2,3</Custom2DField>
        </Connectivity></LEGOPrimitive>)"));
    std::vector<int> codes;
    for (auto& place:places) codes.push_back(place.code);
    require(codes==std::vector<int>{5,6,7,8,9,11,14,15,16,17});
    for (auto invalid:{"<Box/>","<Sphere radius='-1'/>","<Capsule/>"}) {
        try {
            brick_colliders(bytes(std::string("<LEGOPrimitive><Collision>")+invalid+"</Collision></LEGOPrimitive>"));
        } catch (const std::exception&) { continue; }
        throw std::runtime_error("invalid collider accepted");
    }
}
