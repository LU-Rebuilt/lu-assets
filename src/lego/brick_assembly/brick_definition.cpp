#include "lego/brick_assembly/brick_definition.h"
#include "common/xml/xml_doc.h"
#include "lego/lxfml/lxf_archive.h"
#include "lego/lxfml/lxfml_reader.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>
#include <stdexcept>

namespace lu::assets {
// Limit recursion before handing untrusted bytes to the recursive XML reader.
void check_brick_xml(std::span<const uint8_t> data, size_t max_bytes) {
    if (data.empty() || data.size() > max_bytes) throw std::runtime_error("invalid XML size");
    const std::string_view xml(reinterpret_cast<const char*>(data.data()),data.size());
    std::size_t depth = 0, pos = 0;
    while ((pos = xml.find('<',pos)) != xml.npos) {
        if (xml.substr(pos,4) == "<!--") {
            const auto end = xml.find("-->",pos+4);
            if (end == xml.npos) throw std::runtime_error("unterminated XML comment");
            pos = end+3;
            continue;
        }
        if (xml.substr(pos,2) == "<!") throw std::runtime_error("unsupported XML declaration");
        if (xml.substr(pos,2) == "<?") {
            const auto end = xml.find("?>",pos+2);
            if (end == xml.npos) throw std::runtime_error("unterminated processing instruction");
            pos = end+2;
            continue;
        }
        auto end = pos+1;
        char quote = 0;
        for (;end < xml.size();++end) {
            const char ch = xml[end];
            if (ch=='<') throw std::runtime_error("malformed XML tag");
            if (quote) {
                if (ch==quote) quote = 0;
            } else if (ch=='>' ) break;
            else if (ch=='"' || ch=='\'') quote = ch;
        }
        if (end==xml.size()) throw std::runtime_error("unterminated XML tag");
        if (xml[pos+1] == '/') {
            if (!depth) throw std::runtime_error("unbalanced XML");
            --depth;
        } else if (xml[end-1] != '/' && ++depth > 128) {
            throw std::runtime_error("XML exceeds nesting limit");
        }
        pos = end+1;
    }
    if (depth) throw std::runtime_error("unbalanced XML");
}

std::vector<uint8_t> brick_xml(std::span<const uint8_t> source, size_t max_bytes) {
    if (source.empty() || source.size() > max_bytes) throw std::runtime_error("invalid model size");
    std::vector<uint8_t> result;
    if (source.size() >= 2 && source[0]=='P' && source[1]=='K') result = assets::read_lxf(source,max_bytes);
    else result.assign(source.begin(), source.end());
    check_brick_xml(result,max_bytes);
    return result;
}

LxfmlFile placed_bricks(std::span<const uint8_t> xml) {
    auto document=xml_parse(xml);
    // Static geometry has no dependency on authoring app versions, views or
    // step references. Inventory still reads these from the original bytes.
    if(auto root=document.root()) std::erase_if(root->children,[](const auto& n) {
        return n.is_element() && (n.name=="Meta" || n.name=="Cameras" || n.name=="BuildingInstructions");
    });
    auto parsed=lxfml_parse(document);
    // Some exporters annotate every Part. The assembly path already verifies
    // its single bone independently, so only the explicit rigid tag is safe.
    if(auto root=document.root()) for(auto group:root->elements("Bricks"))
        for(auto brick:group->elements("Brick")) for(auto part:brick->elements("Part"))
            if(auto type=part->attr_value("partType");type && *type!="rigid")
                throw std::runtime_error("unsupported partType "+type->substr(0,64));
    // Static group membership is redundant once all bones are placed. A
    // non-identity group or embedded geometry needs explicit interpretation.
    auto check_group=[&](const auto& self,const XmlNode& node)->void {
        if(auto t=node.attr_value("transformation");t && *t!="1,0,0,0,1,0,0,0,1,0,0,0")
            throw std::runtime_error("unsupported BrickGroupSystem transform");
        for(auto child:node.elements()) {
            if(child->name!="Group") throw std::runtime_error("unknown BrickGroupSystem content");
            self(self,*child);
        }
    };
    if(auto root=document.root()) for(auto systems:root->elements("GroupSystems"))
        for(auto group:systems->elements("BrickGroupSystem")) check_group(check_group,*group);
    if (parsed.bricks.empty()) throw std::runtime_error("no placed bricks");
    std::erase_if(parsed.unmodeled,[](const auto& note) {
        if(note=="LXFML/Bricks/Brick/Part@partType" || note=="LXFML/GroupSystems/BrickGroupSystem")
            return true;
        if (note.find(" (not ")!=note.npos || note.find("/Part")!=note.npos || note.find("/Brick")!=note.npos)
            throw std::runtime_error("unresolved LXFML data " + note.substr(0,160));
        return false;
    });
    return parsed;
}

BrickVector BrickTransform::direction(BrickVector v) const {
    BrickVector r;
    for (int i=0;i<3;++i) r[i]=v[0]*a[i]+v[1]*b[i]+v[2]*c[i];
    return r;
}

BrickVector BrickTransform::point(BrickVector v) const {
    auto r=direction(v);
    for (int i=0;i<3;++i) r[i]+=t[i];
    return r;
}

BrickTransform BrickTransform::compose(const BrickTransform& local) const {
    return {direction(local.a),direction(local.b),direction(local.c),point(local.t)};
}

BrickTransform bone_transform(const LxfmlBone& bone) {
    if (bone.has_transformation) {
        auto p=bone.transform;
        return {{p[0],p[1],p[2]},{p[3],p[4],p[5]},{p[6],p[7],p[8]},{p[9],p[10],p[11]}};
    }
    float rad=bone.angle*std::numbers::pi_v<float>/180.f;
    float x=bone.ax,y=bone.ay,z=bone.az;
    if (rad==0) return {{1,0,0},{0,1,0},{0,0,1},{bone.tx,bone.ty,bone.tz}};
    float norm=std::hypot(x,y,z);
    if (!std::isfinite(norm) || norm==0) throw std::runtime_error("invalid rotation axis");
    x/=norm; y/=norm; z/=norm;
    float k=std::cos(rad),s=std::sin(rad),r=1-k;
    return {{k+x*x*r,y*x*r+s*z,z*x*r-s*y},{x*y*r-s*z,k+y*y*r,z*y*r+s*x},
            {x*z*r+s*y,y*z*r-s*x,k+z*z*r},{bone.tx,bone.ty,bone.tz}};
}

std::vector<uint8_t> brick_definition(std::span<const uint8_t> archive,int design,size_t max_bytes) {
    return read_brick_archive_entry(archive,"Primitives/"+std::to_string(design)+".xml",max_bytes);
}

namespace {
float number(const XmlNode& node,const char* key,float fallback=0) {
    auto value=node.attr_value(key);
    if (!value) return fallback;
    size_t end=0;
    float n=std::stof(*value,&end);
    if (end!=value->size() || !std::isfinite(n)) throw std::runtime_error("invalid brick coordinate");
    return n;
}

BrickTransform frame(const XmlNode& node) {
    LxfmlBone bone;
    bone.has_transformation=false;
    bone.angle=number(node,"angle");
    bone.ax=number(node,"ax"); bone.ay=number(node,"ay"); bone.az=number(node,"az");
    bone.tx=number(node,"tx"); bone.ty=number(node,"ty"); bone.tz=number(node,"tz");
    return bone_transform(bone);
}
}

std::vector<BrickCollider> brick_colliders(std::span<const uint8_t> xml) {
    auto doc=xml_parse(xml);
    if (!doc.root() || doc.root()->name!="LEGOPrimitive") throw std::runtime_error("expected LEGOPrimitive");
    std::vector<BrickCollider> out;
    for (auto group:doc.root()->elements("Collision")) for (auto c:group->elements()) {
        if (c->name=="Box") {
            BrickVector half{number(*c,"sX"),number(*c,"sY"),number(*c,"sZ")};
            for (float h:half) if (h<=0) throw std::runtime_error("invalid box extent");
            out.push_back({BrickCollider::Box,frame(*c),half});
        } else if (c->name=="Sphere") {
            float r=number(*c,"radius");
            if (r<=0) throw std::runtime_error("invalid sphere radius");
            out.push_back({BrickCollider::Sphere,frame(*c),{},r});
        } else throw std::runtime_error("unsupported collider "+c->name);
    }
    return out;
}

std::vector<BrickConnector> brick_connectors(std::span<const uint8_t> xml) {
    std::vector<BrickConnector> out;
    auto doc=lu::assets::xml_parse(xml);
    auto group=doc.root()?doc.root()->child("Connectivity"):nullptr;
    if(!group) return out;
    for(auto c:group->elements()) {
        using F=ConnectorFamily;
        BrickConnector site;
        if(c->name=="Axel") site.family=F::Axel;
        else if(c->name=="Hinge") site.family=F::Hinge;
        else if(c->name=="Fixed") site.family=F::Fixed;
        else if(c->name=="Ball") site.family=F::Ball;
        else if(c->name=="Slider") site.family=F::Slider;
        else if(c->name=="Gear") site.family=F::Gear;
        else if(c->name=="Rail") site.family=F::Rail;
        else if(c->name!="Custom2DField") continue;
        auto transform=frame(*c);
        int type=std::stoi(c->attr_value("type").value_or("-1"));
        if(type<0) throw std::runtime_error("invalid connector type");
        site.type=type;
        site.position=transform.t;
        // The gear's circular face lies in XY (e.g. 3647 and 3648).
        site.axis=site.family==F::Gear?transform.c:transform.b;
        site.tangent=transform.a;
        if(site.family!=F::Field) {
            site.length=number(*c,"length");
            site.radius=number(*c,"radius");
            site.teeth=std::stoi(c->attr_value("toothCount").value_or("0"));
            site.axes=std::stoi(c->attr_value("axes").value_or("0"));
            site.oriented=number(*c,"oriented")!=0;
            site.grabbing=number(*c,"grabbing")!=0;
            site.require_grabbing=number(*c,"requireGrabbing")!=0;
            site.start_capped=number(*c,"startCapped")!=0;
            site.end_capped=number(*c,"endCapped")!=0;
            if((site.family==F::Axel || site.family==F::Slider || (site.family==F::Rail && type==0)) && site.length<=0)
                throw std::runtime_error("invalid connector length");
            if(site.family==F::Gear && (site.radius<=0 || site.teeth<=0))
                throw std::runtime_error("invalid gear");
            out.push_back(site);
            continue;
        }
        // The client stores the stud and receiver fields on a half-stud grid.
        int width=std::stoi(c->attr_value("width").value_or("0"));
        if (width==INT32_MAX) throw std::runtime_error("invalid field width");
        ++width;
        if(width<=0) continue;
        std::istringstream cells(c->text());
        std::string cell;
        for(int i=0;std::getline(cells,cell,',');++i) {
            int code;
            if(!(std::istringstream(cell)>>code)) continue;
            bool stud=type==23 && code>=0 && code<=4;
            // Code 16 is the side socket for a stud in a Technic hole (e.g. 6541).
            bool receiver=type==22 && code>=5 && code<=17;
            if(stud || receiver) {
                site.cell=code;
                site.position=transform.point({.4f*(i%width),0,.4f*(i/width)});
                out.push_back(site);
            }
        }
    }
    return out;
}

} // namespace lu::assets
