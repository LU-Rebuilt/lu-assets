#include "lego/ldraw/ldraw.h"
#include "common/xml/xml_doc.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <locale>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace lu::assets {
namespace {

using View = std::string_view;
using Error = std::runtime_error;
using Vec = std::array<double, 3>;
using Matrix = std::array<Vec, 3>;
using Reader = std::function<std::string(View)>;

struct Placement {
    Matrix r{{{1,0,0}, {0,1,0}, {0,0,1}}};
    Vec t{};
};

Placement compose(const Placement& a, const Placement& b) {
    Placement out;
    for (int i = 0; i != 3; ++i) {
        out.r[i].fill(0);
        out.t[i] = a.t[i];
        for (int j = 0; j != 3; ++j) {
            out.t[i] += a.r[i][j] * b.t[j];
            for (int k = 0; k != 3; ++k) out.r[i][k] += a.r[i][j] * b.r[j][k];
        }
    }
    return out;
}

View trim(View text) {
    constexpr View spaces = " \t\r\n";
    auto start = text.find_first_not_of(spaces);
    if (start == View::npos) return {};
    return text.substr(start, text.find_last_not_of(spaces) - start + 1);
}

View token(View& line) {
    line = trim(line);
    auto word = line.substr(0, line.find_first_of(" \t"));
    line.remove_prefix(word.size());
    return word;
}

std::string lower(View name) {
    std::string key(name);
    for (auto& c : key) if ('A' <= c && c <= 'Z') c += 'a' - 'A';
    return key;
}

std::string path(View raw) {
    std::string name(trim(raw));
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.size() > 1024 || name.find(':') != name.npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }))
        throw Error("invalid reference name");
    View rest(name);
    while (true) {
        auto component = rest.substr(0, rest.find('/'));
        if (component.empty() || component == ".." || component == "." ||
            component.back() == ' ' || component.back() == '.') throw Error("unsafe reference " + name);
        if (component.size() == rest.size()) break;
        rest.remove_prefix(component.size() + 1);
    }
    return name;
}

double number(View word) {
    word = trim(word);
    if (word.starts_with('+')) word.remove_prefix(1);
    if (word.empty()) throw Error("missing number");
    double value{};
#ifdef __APPLE__
    // Apple libc++ lacks floating-point from_chars on supported SDKs.
    std::istringstream input{std::string(word)};
    input.imbue(std::locale::classic());
    if (!(input >> std::noskipws >> value) || !input.eof() || !std::isfinite(value))
        throw Error("invalid number");
#else
    auto end = word.data() + word.size();
    auto r = std::from_chars(word.data(), end, value);
    if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(value)) throw Error("invalid number");
#endif
    return value;
}

int id(View word) {
    int n{};
    if (word.empty()) throw Error("missing ID");
    auto end = word.data() + word.size();
    auto r = std::from_chars(word.data(), end, n);
    if (r.ec != std::errc{} || r.ptr != end || n <= 0) throw Error("invalid design or material ID " + std::string(word));
    return n;
}

struct Mappings {
    std::set<std::string> decorated;
    std::map<std::string, Placement> pivots;
    std::map<std::string, std::string> designs;
    std::map<std::string, std::string> colors{
        {"0","26"}, {"1","23"}, {"2","28"}, {"4","21"}, {"14","24"},
        {"15","1"}, {"19","5"}, {"71","194"}, {"72","199"}
    };

    Mappings() {
        // Regular LU bricks start at their first stud and rest on Y=0.
        // LDraw places the center of the top face at the origin.
        auto regular = [&](int design, int width, int depth, int plates) {
            pivots[std::to_string(design) + ".dat"].t =
                {-.4 * (width - 1), -.32 * plates, .4 * (depth - 1)};
        };
        struct Size { int design, width, depth; };
        constexpr Size bricks[] = {
            {3001,4,2}, {3002,3,2}, {3003,2,2}, {3004,2,1}, {3005,1,1},
            {3006,10,2}, {3007,8,2}, {3008,8,1}, {3009,6,1}, {3010,4,1}
        };
        constexpr Size plates[] = {
            {3020,4,2}, {3021,3,2}, {3022,2,2}, {3023,2,1}, {3024,1,1},
            {3028,12,6}, {3029,12,4}, {3030,10,4}, {3031,4,4}, {3032,6,4},
            {3033,10,6}, {3034,8,2}, {3035,8,4}, {3036,8,6}, {3795,6,2},
            {3460,8,1}, {3710,4,1}, {3666,6,1}, {4477,10,1}, {2431,4,1},
            {6636,6,1}, {4162,8,1}, {63864,3,1}, {3069,2,1}, {3070,1,1}
        };
        for (auto [design, width, depth] : bricks) regular(design, width, depth, 3);
        for (auto [design, width, depth] : plates) regular(design, width, depth, 1);
        // Only explicitly identified part variants. Printed suffixes carry
        // decoration data and must never be stripped to force a match.
        for (auto design : {"3069", "3070"}) {
            auto alias = std::string(design) + "b.dat";
            pivots[alias] = pivots.at(std::string(design) + ".dat");
            designs[alias] = design;
        }
    }

    void load(const XmlDocument& doc) {
        auto root = doc.root();
        if (!root || root->name != "LDrawMapping") throw Error("expected an LDrawMapping document");
        // Import uses the last applicable record of each kind.
        for (auto node : root->elements()) {
            if (node->attr_value("type") == "from_lego") continue;
            auto key = lower(node->attr_value("ldraw").value_or(""));
            auto target = node->attr_value("lego");
            if (node->name == "Material" && target) colors[key] = *target;
            if (node->name == "Brick" && target) designs[key] = *target;
            if (node->name=="Decoration" && target && node->attr("angle")) decorated.insert(key);
            else if (node->name!="Transformation") continue;
            if (target) designs[key] = *target;
            auto value = [&](View field) { return number(node->attr_value(field).value_or("")); };
            auto& pivot = pivots[key];
            pivot = {};
            pivot.t = {value("tx"), value("ty"), value("tz")};
            double a = value("angle");
            if (a == 0) continue;
            double x = value("ax"), y = value("ay"), z = value("az");
            double n = std::hypot(x, y, z);
            if (!(n > 0) || !std::isfinite(n)) throw Error("invalid mapping axis for " + key);
            x /= n;
            y /= n;
            z /= n;
            double c = std::cos(a), s = std::sin(a), k = 1 - c;
            pivot.r = {{{c+x*x*k, x*y*k-z*s, x*z*k+y*s},
                        {x*y*k+z*s, c+y*y*k, y*z*k-x*s},
                        {x*z*k-y*s, y*z*k+x*s, c+z*z*k}}};
        }
    }
};

struct Reference {
    size_t line;
    std::string name;
    std::string color;
    Placement transform;
};

struct Model {
    std::vector<Reference> parts;
    size_t geometry_line{};
};

struct Document {
    std::map<std::string, Model> models;
    std::string first;
};

std::string location(View file, View model, size_t line) {
    return std::string(file) + (model.empty() ? "" : " [" + std::string(model) + "]") +
        ":" + std::to_string(line) + ": ";
}

struct Converter {
    static constexpr View footer = "</Bricks></LXFML>\n";
    Reader reader;
    std::function<void(View, unsigned)> on_decal;
    Mappings mappings;
    std::map<std::string, Document> files;
    std::set<const Model*> active;
    size_t remaining_bytes = 64u << 20;
    size_t remaining_refs = 1'000'000;
    size_t remaining_visits = 1'000'000;
    size_t remaining_sections = 65'536;
    unsigned index = 0;
    std::ostringstream xml;

    Document& parse(View file, View source) {
        if (source.size() > remaining_bytes) throw Error("model source budget exceeded");
        remaining_bytes -= source.size();
        if (files.size() >= 4096) throw Error("too many external documents");
        auto& doc = files[lower(file)];
        if (source.starts_with("\xEF\xBB\xBF")) source.remove_prefix(3);
        std::string key;
        bool closed = false;
        size_t line_no = 0;
        while (!source.empty()) {
            auto line = source.substr(0, source.find_first_of("\r\n"));
            source.remove_prefix(line.size());
            if (!source.empty()) {
                auto end = source.front();
                source.remove_prefix(1);
                if (end == '\r' && source.starts_with('\n')) source.remove_prefix(1);
            }
            ++line_no;
            try {
                auto type = token(line);
                if (type.empty()) continue;
                if (type == "0") {
                    auto meta = lower(token(line));
                    if (meta == "file") {
                        if (!remaining_sections) throw Error("MPD section budget exceeded");
                        --remaining_sections;
                        key = lower(path(line));
                        if (doc.models.contains("") || doc.models.contains(key))
                            throw Error("duplicate or ambiguous MPD section " + key);
                        if (doc.models.empty()) doc.first = key;
                        doc.models.emplace(key, Model{});
                        closed = false;
                    } else if (meta == "nofile") closed = true;
                    continue;
                }
                if (closed) throw Error("data outside MPD section");
                auto& model = doc.models[key];
                if (type == "2" || type == "3" || type == "4" || type == "5") {
                    model.geometry_line = line_no;
                    continue;
                }
                if (type != "1") throw Error("invalid line type");
                if (!remaining_refs) throw Error("reference budget exceeded");
                --remaining_refs;
                Reference ref{line_no, {}, std::string(token(line)), {}};
                for (double& v : ref.transform.t) v = number(token(line));
                for (auto& row : ref.transform.r) for (double& v : row) v = number(token(line));
                ref.name = path(line);
                model.parts.push_back(std::move(ref));
            } catch (const Error& e) {
                throw Error(location(file, key, line_no) + e.what());
            }
        }
        if (doc.models.empty()) throw Error("empty model " + std::string(file));
        return doc;
    }

    void place(std::string key, const std::string& color, Placement world) {
        // Match only pXX patterns on a known base, retaining the mould variant.
        if (mappings.decorated.contains(key)) {
            if (!on_decal) throw Error("decoration requires a warning handler: " + key);
            on_decal(key, index);
        } else if (on_decal && !mappings.pivots.contains(key) && !mappings.designs.contains(key)) {
            const auto pos=key.size()>=8 ? key.size()-7 : key.npos;
            if (pos!=key.npos && key[pos]=='p' && key.ends_with(".dat") &&
                key.substr(pos+1,2).find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz")==key.npos) {
                auto base=key.substr(0,pos)+".dat";
                if (mappings.pivots.contains(base)) {
                    on_decal(key, index);
                    key=std::move(base);
                }
            }
        }
        auto p = mappings.pivots.find(key);
        if (p == mappings.pivots.end()) throw Error("missing part transformation " + key);
        auto material = mappings.colors.find(color);
        if (color == "16" || color == "24" || material == mappings.colors.end())
            throw Error("unresolved color " + color);
        int mid = id(material->second);
        int design = id(mappings.designs.contains(key) ? mappings.designs.at(key) :
            key.substr(0, key.size() - 4));

        // LDraw -> LU is a half turn around X. Conjugate the world matrix
        // before applying the part-local pivot, measured in LU units.
        constexpr Vec signs{1,-1,-1};
        for (int i = 0; i != 3; ++i) {
            world.t[i] *= .04 * signs[i];
            for (int j = 0; j != 3; ++j) world.r[i][j] *= signs[i] * signs[j];
        }
        auto t = compose(world, p->second);
        auto& [a,b,c] = t.r;
        double det = a[0]*(b[1]*c[2]-b[2]*c[1]) - a[1]*(b[0]*c[2]-b[2]*c[0]) +
                     a[2]*(b[0]*c[1]-b[1]*c[0]);
        if (!std::isfinite(det) || det == 0) throw Error("singular or invalid transform");
        xml << "<Brick refID=\"" << index << "\" designID=\"" << design << "\">"
            << "<Part refID=\"" << index << "\" designID=\"" << design
            << "\" materials=\"" << mid << "\"><Bone refID=\"" << index << "\" transformation=\"";
        auto write = [&](double x) {
            if (!std::isfinite(x) || std::abs(x) > std::numeric_limits<float>::max())
                throw Error("placement overflow");
            xml << (x == 0 ? 0 : x);
        };
        // LXFML stores the three transformed basis columns then translation.
        for (int j = 0; j != 3; ++j) for (auto& row : t.r) {
            write(row[j]);
            xml << ',';
        }
        for (int i = 0; i != 3; ++i) {
            if (i) xml << ',';
            write(t.t[i]);
        }
        xml << "\"/></Part></Brick>\n";
        if (xml.tellp() > std::streampos((64u << 20) - footer.size()))
            throw Error("expanded LXFML exceeds 64 MiB");
        ++index;
    }

    void expand(View file, const Document& doc, const std::string& key,
                const Placement& parent, const std::string& inherited) {
        auto& model = doc.models.at(key);
        if (active.size() >= 64) throw Error("submodel depth exceeded");
        if (!active.insert(&model).second) throw Error("cyclic reference");
        if (model.geometry_line)
            throw Error(location(file, key, model.geometry_line) + "raw geometry is unsupported");
        if (model.parts.empty()) throw Error("empty submodel " + key);
        for (auto& ref : model.parts) {
            try {
                if (!remaining_visits) throw Error("expanded reference budget exceeded");
                --remaining_visits;
                auto transform = compose(parent, ref.transform);
                const auto& color = ref.color == "16" ? inherited : ref.color;
                auto name = lower(ref.name);
                if (doc.models.contains(name)) {
                    expand(file, doc, name, transform, color);
                } else if (name.ends_with(".dat")) {
                    place(name, color, transform);
                } else {
                    if (!reader || !(name.ends_with(".ldr") || name.ends_with(".mpd")))
                        throw Error("unresolved submodel");
                    auto slash = file.rfind('/');
                    auto rel = slash == file.npos ? ref.name : std::string(file.substr(0, slash + 1)) + ref.name;
                    if (rel.size() > 1024) throw Error("external path too long");
                    auto canonical = lower(rel);
                    if (!files.contains(canonical)) parse(rel, reader(rel));
                    auto& sub = files.at(canonical);
                    expand(rel, sub, sub.first, transform, color);
                }
            } catch (const std::exception& e) {
                throw Error(location(file, key, ref.line) + ref.name + " -> " + e.what());
            }
        }
        active.erase(&model);
    }
};
} // namespace

std::string ldraw_convert(std::string_view source, std::string_view mapping_xml, Reader read_submodel,
                          std::function<void(View, unsigned)> on_decal) {
    Converter converter;
    converter.reader = std::move(read_submodel);
    converter.on_decal = std::move(on_decal);
    if (!mapping_xml.empty()) converter.mappings.load(xml_parse(mapping_xml));
    auto& doc = converter.parse("<source>", source);
    auto& xml = converter.xml;
    xml.imbue(std::locale::classic());
    xml.precision(10);
    xml << "<LXFML versionMajor=\"5\" versionMinor=\"0\" name=\"LDraw\"><Bricks>\n";
    converter.expand("<source>", doc, doc.first, Placement{}, "16");
    xml << Converter::footer;
    return xml.str();
}

} // namespace lu::assets
