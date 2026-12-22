#include "netdevil/modular/modular.h"
#include "netdevil/modular/pose.h"
#include "netdevil/database/fdb/fdb_view.h"
#include "common/xml/xml_doc.h"
#include "gamebryo/nif/nif_reader.h"

#include <charconv>
#include <fstream>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <type_traits>

namespace lu::modular {
namespace {
using namespace lu::assets;
namespace fs=std::filesystem;
void check(bool ok,const char* msg) { if(!ok) throw std::runtime_error(msg); }

template<class T> T number(std::string_view value) {
    T result{};
    if constexpr (std::is_floating_point_v<T>) {
        // Use the same decimal point even on platforms without floating from_chars.
        std::istringstream input{std::string(value)};
        input.imbue(std::locale::classic());
        check(!value.starts_with('+') && (input >> std::noskipws >> result) &&
              input.eof() && std::isfinite(result),"invalid modular number");
    } else {
        auto end=value.data()+value.size();
        const auto parsed=std::from_chars(value.data(),end,result);
        check(parsed.ec==std::errc{} && parsed.ptr==end,"invalid modular number");
    }
    return result;
}
const XmlNode& child(const XmlNode& n,const char* key) {
    const auto* item=n.child(key);
    check(item,"missing modular XML element");
    return *item;
}
std::string attr(const XmlNode& n,const char* key) {
    auto value=n.attr_value(key);
    check(value && !value->empty(),"missing modular XML attribute");
    return *value;
}
const XmlNode& root(const XmlDocument& doc) {
    check(doc.root(),"missing modular XML root");
    return *doc.root();
}

std::string lower(std::string s) {
    for(char& c:s) if(c>='A' && c<='Z') c+='a'-'A';
    return s;
}
fs::path resolve(const fs::path& base,std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    const auto relative=fs::u8path(name);
    check(!relative.has_root_path() && !relative.empty(),"invalid module path");
    auto path=base;
    for(const auto& part:relative) {
        check(part!=".." && part!=".","invalid module path");
        if(fs::exists(path/part)) path/=part;
        else {
            fs::path match;
            for(const auto& e:fs::directory_iterator(path))
                if(lower(e.path().filename().string())==lower(part.string())) {
                    check(match.empty(),"ambiguous module asset");
                    match=e.path();
                }
            check(!match.empty(),"missing module asset");
            path=match;
        }
        path=fs::canonical(path);
        const auto rel=path.lexically_relative(base);
        check(!rel.empty() && *rel.begin()!="..","module asset escapes client resources");
    }
    return path;
}
std::vector<uint8_t> read(const fs::path& path,size_t limit) {
    const auto n=fs::file_size(path);
    check(n && n<=limit,"modular resource exceeds byte limit or is empty");
    std::vector<uint8_t> bytes(n);
    std::ifstream in(path,std::ios::binary);
    check(bool(in.read(reinterpret_cast<char*>(bytes.data()),n)),"cannot read modular resource");
    return bytes;
}

using Anchors=std::map<std::string,Pose>;
Anchors anchors(const NifFile& file) {
    check(!file.roots.empty(),"missing module root");
    std::map<int32_t,const NifNode*> nodes;
    for(auto& n:file.nodes) nodes.emplace(n.block_index,&n);
    std::vector<std::pair<int32_t,Pose>> pending{{file.roots.front(),{}}};
    std::set<int32_t> visited;
    Anchors result;
    while(!pending.empty()) {
        auto [id,parent]=pending.back();
        pending.pop_back();
        check(visited.insert(id).second,"cyclic or shared module node");
        auto it=nodes.find(id);
        if(it==nodes.end()) continue; // a block that is not a scene node
        const auto& n=*it->second;
        bool lod=n.type_name=="NiLODNode";
        auto pose=parent.child(n,id==file.roots.front() && (lod || n.type_name=="NiNode"));
        if(!n.name.empty()) result.try_emplace(n.name,pose);
        // Like the client's search by name (0x1169ab0): every child in order, hidden or not.
        for(size_t j=n.children.size();j>0;--j)
            if(n.children[j-1]!=-1) pending.emplace_back(n.children[j-1],pose);
    }
    return result;
}

struct Part {
    int32_t lot{}, module{-1}, render{-1}, slot{-1};
    std::string xml,asset;
};
struct Plan {
    int32_t first{};
    std::vector<std::tuple<int32_t,int32_t,std::string>> edges;
    std::array<float,4> rotation{};
    bool operator==(const Plan&) const = default;
};
Plan topology(std::string_view xml) {
    auto doc=xml_parse(xml);
    const auto& top=child(root(doc),"topology");
    Plan p;
    p.first=number<int32_t>(attr(child(top,"rootPart"),"value"));
    for(auto* edge:top.elements("connection"))
        p.edges.emplace_back(number<int32_t>(attr(*edge,"myPartid")),
            number<int32_t>(attr(*edge,"connectingPart")),attr(*edge,"myLocation"));
    const auto& rotation=child(child(child(root(doc),"Placement"),"AdditionalModelRotation"),"Rotation");
    size_t i=0;
    for(auto key:{"x","y","z","w"}) p.rotation[i++]=number<float>(attr(rotation,key));
    return p;
}
} // namespace

std::vector<int32_t> parse_lots(std::string_view text) {
    if(text.starts_with("0:")) text.remove_prefix(2); // Inventory XML wraps the string.
    std::vector<int32_t> lots;
    while(true) {
        check(lots.size()<7,"invalid assemblyPartLOTs");
        // The client accepts entries without the LDF type and any of these separators, and
        // writes ';' itself (0xcd4ed0, 0xc366ae).
        if(text.starts_with("1:")) text.remove_prefix(2);
        auto end=text.find_first_of("+;,");
        auto lot=number<int32_t>(text.substr(0,end));
        check(lot>0 && std::find(lots.begin(),lots.end(),lot)==lots.end(),"invalid or duplicate module LOT");
        lots.push_back(lot);
        if(end==text.npos) break;
        text.remove_prefix(end+1);
    }
    check(lots.size()==3 || lots.size()==7,"expected three rocket or seven car parts");
    return lots;
}

Assembly assemble(const fs::path& client,std::string_view text,size_t max_mesh_bytes) {
    const auto lots=parse_lots(text);
    auto base=fs::canonical(client);
    if(lower(base.filename().string())!="res") base=resolve(base,"res");
    std::map<int32_t,Part> parts;
    for(auto lot:lots) parts[lot].lot=lot;
    Assembly result;
    std::optional<Plan> plan;
    std::map<int32_t,Part*> slots;
    {
        result.database=resolve(base,"cdclient.fdb");
        const auto data=read(result.database,UINT32_MAX);
        const FdbView db(data);
        db.visit("ComponentsRegistry",[&](auto row){
            auto it=parts.find(row.integer("id"));
            if(it==parts.end()) return;
            auto type=row.integer("component_type");
            if(type!=2 && type!=28) return;
            auto& id=type==2?it->second.render:it->second.module;
            check(id==-1,"ambiguous module component");
            id=row.integer("component_id");
        });
        for(auto& [lot,p]:parts) check(p.module>=0 && p.render>=0,"LOT has no module or render component");
        db.visit("ModuleComponent",[&](auto row){
            auto id=row.integer("id");
            for(auto& [lot,p]:parts) if(p.module==id) {
                auto kind=row.integer("buildType");
                check(kind==(lots.size()==3?3:6),"mixed or unsupported module type");
                result.build_type=kind;
                p.slot=row.integer("partCode");
                check(p.slot>=0 && size_t(p.slot)<lots.size() && slots.emplace(p.slot,&p).second,
                      "duplicate or invalid module slot");
                p.xml=row.text("xml");
            }
        });
        check(slots.size()==lots.size(),"unknown module");
        db.visit("RenderComponent",[&](auto row){
            auto id=row.integer("id");
            for(auto& [lot,p]:parts) if(p.render==id) p.asset=row.text("render_asset");
        });
        db.visit("ModularBuildComponent",[&](auto row){
            if(row.integer("buildType")!=result.build_type) return;
            auto next=topology(row.text("xml"));
            check(!plan || next==*plan,"ambiguous station topology");
            plan=std::move(next);
        });
    }
    check(plan && slots.contains(plan->first),"missing modular station or root");
    auto [x,y,z,w]=plan->rotation;
    result.rotation={x,y,z,w};
    std::map<int32_t,Anchors> sockets;
    auto add=[&](int32_t slot) {
        check(slots.contains(slot) && !sockets.contains(slot),"invalid topology or cycle");
        auto& p=*slots.at(slot);
        auto path=resolve(base,p.asset);
        check(lower(path.extension().string())==".nif","expected a NIF module");
        auto bytes=read(path,max_mesh_bytes);
        max_mesh_bytes-=bytes.size();
        auto& instance=result.parts.emplace_back();
        instance.lot=p.lot;
        instance.slot=slot;
        instance.asset=path;
        instance.nif=nif_parse(bytes);
        sockets.emplace(slot,anchors(instance.nif));
    };
    // As the client does (AssembleNIF, 0xc8c150): the part's root is attached under the node of
    // its parent that the connection names. A node of the same name in the part itself plays no
    // role. Without that node the part, and what hangs on it, is not shown.
    add(plan->first);
    std::set<int32_t> reached{plan->first};
    for(size_t i=0;i<result.parts.size();++i) {
        for(const auto& [parent,slot,name]:plan->edges) {
            if(parent!=result.parts[i].slot) continue;
            const auto& nodes=sockets.at(parent);
            const auto node=nodes.find(name);
            if(node==nodes.end()) continue;
            add(slot);
            reached.insert(slot);
            const auto& from=result.parts[i];
            const Pose at{from.basis,from.offset,from.scale};
            auto& part=result.parts.back();
            const Point p=node->second.origin;
            part.offset=at.point({p[0],p[1],p[2]});
            for(size_t k=0;k<3;++k) part.basis[k]=at.rotate(node->second.basis[k]);
            part.scale=at.scale*node->second.scale;
        }
    }
    std::set<int32_t> known{plan->first};
    for(const auto& [parent,slot,name]:plan->edges) known.insert(slot);
    for(auto& [slot,part]:slots) {
        check(known.contains(slot),"disconnected modular assembly");
        if(!reached.contains(slot)) result.unattached.push_back(part->lot);
    }
    return result;
}
} // namespace lu::modular
