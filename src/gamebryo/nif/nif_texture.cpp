#include "gamebryo/nif/nif_texture.h"

#include "microsoft/dds/dds_writer.h"

#include <algorithm>
#include <cmath>

namespace lu::assets {

namespace fs = std::filesystem;

namespace {

int64_t whole(const NifObject& o, const char* name) {
    const NifValue* v = o.find(name);
    if (!v || !v->is_int()) throw NifError(std::string("a picture without its ") + name);
    return v->as_int();
}
int64_t whole(const NifValue::Fields& fields, const char* name) {
    for (const auto& f : fields) if (f.name == name) return f.value.as_int();
    throw NifError(std::string("a picture without its ") + name);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return s;
}
std::string text(const fs::path& p) {
    const auto u = p.generic_u8string();
    return {u.begin(), u.end()};
}

} // namespace

DdsImage nif_embedded_texture(const NifFile& nif, int32_t block) {
    if (block < 0 || static_cast<size_t>(block) >= nif.objects.size()) throw NifError("no picture is there");
    const NifObject& o = nif.objects[static_cast<size_t>(block)];
    if (o.type != "NiPixelData" && o.type != "NiPersistentSrcTextureRendererData") throw NifError("a " + o.type + " is not a picture");
    const NifValue* levels = o.find("Mipmaps");
    const NifValue* pixels = o.find("Pixel Data");
    if (!levels || levels->list().empty() || !pixels) throw NifError("the picture is empty");
    const auto& level = levels->list().front().fields();
    const auto width = static_cast<uint32_t>(whole(level, "Width")), height = static_cast<uint32_t>(whole(level, "Height"));
    const auto offset = static_cast<size_t>(whole(level, "Offset"));
    const auto& bytes = pixels->bytes();
    if (width == 0 || height == 0 || width > 16384 || height > 16384 || offset > bytes.size()) throw NifError("the picture has an impossible size");

    const int64_t format = whole(o, "Pixel Format");
    if (format >= 4 && format <= 6) {  // DXT1, DXT3, DXT5
        DdsFile dds{};
        dds.width = dds.header.width = width;
        dds.height = dds.header.height = height;
        dds.header.size = 124;
        dds.header.pixel_format.size = 32;
        dds.header.pixel_format.flags = DDPF_FOURCC;
        dds.header.pixel_format.four_cc = format == 4 ? FOURCC_DXT1 : format == 5 ? FOURCC_DXT3 : FOURCC_DXT5;
        const auto file = dds_write(dds, std::span(bytes).subspan(offset));
        return dds_decode(file);
    }
    const auto step = static_cast<size_t>(whole(o, "Bits Per Pixel")) / 8;
    if ((format != 0 && format != 1) || (step != 3 && step != 4)) throw NifError("the picture has pixel format " + std::to_string(format));
    if ((bytes.size() - offset) / step / width < height) throw NifError("the picture ends early");
    std::array<int, 4> from{-1, -1, -1, -1};  // red, green, blue, alpha: which byte
    if (const NifValue* channels = o.find("Channels"))
        for (size_t i = 0; i < channels->list().size() && i < step; ++i)
            if (const int64_t type = whole(channels->list()[i].fields(), "Type"); type >= 0 && type < 4) from[static_cast<size_t>(type)] = static_cast<int>(i);
    DdsImage out{width, height, std::vector<uint8_t>(size_t{width} * height * 4)};
    for (size_t i = 0; i < size_t{width} * height; ++i)
        for (size_t c = 0; c < 4; ++c)
            out.rgba[i * 4 + c] = from[c] < 0 ? (c == 3 ? 255 : 0) : bytes[offset + i * step + static_cast<size_t>(from[c])];
    return out;
}

std::optional<fs::path> NifTextureFinder::find(const fs::path& model, const std::string& name) {
    std::string file = name;
    std::replace(file.begin(), file.end(), '\\', '/');
    file = lower(file.substr(file.rfind('/') + 1));
    if (file.empty()) return {};
    std::vector<std::string> names{file};
    if (const size_t dot = file.rfind('.'); dot == file.npos || file.substr(dot) != ".dds") names.push_back(file.substr(0, dot) + ".dds");

    std::error_code ec;
    const fs::path folder = fs::absolute(model, ec).parent_path();
    auto in = [&](const fs::path& where, const std::string& wanted) -> std::optional<fs::path> {
        for (fs::directory_iterator i(where, ec), end; !ec && i != end; i.increment(ec))
            if (lower(text(i->path().filename())) == wanted) return i->path();
        return {};
    };
    for (const auto& n : names) {
        if (auto p = in(folder, n)) return p;
        if (const auto t = in(folder, "textures")) if (auto p = in(*t, n)) return p;
    }

    if (!listed_) {
        listed_ = true;
        if (root_.empty())
            for (fs::path p = folder; p.has_relative_path(); p = p.parent_path())
                if (lower(text(p.filename())) == "res") root_ = p;
        if (!root_.empty())
            for (fs::recursive_directory_iterator i(root_, fs::directory_options::skip_permission_denied, ec), end; !ec && i != end; i.increment(ec)) {
                const std::string n = lower(text(i->path().filename()));
                if (n.ends_with(".dds") || n.ends_with(".tga") || n.ends_with(".bmp") || n.ends_with(".png")) files_.emplace(n, i->path());
            }
    }
    auto shared = [&](const fs::path& p) {  // how much of the way from the top is the same
        const auto a = lower(text(p.parent_path())), b = lower(text(folder));
        size_t n = 0, parts = 0;
        for (; n < a.size() && n < b.size() && a[n] == b[n]; ++n) parts += a[n] == '/';
        const bool whole_name = (n == a.size() || a[n] == '/') && (n == b.size() || b[n] == '/');
        return std::pair<int, int>(static_cast<int>(parts + whole_name), -static_cast<int>(std::count(a.begin(), a.end(), '/')));
    };
    for (const auto& n : names) {
        const auto [from, to] = files_.equal_range(n);
        auto best = to;
        for (auto i = from; i != to; ++i) if (best == to || shared(i->second) > shared(best->second)) best = i;
        if (best != to) return best->second;
    }
    return {};
}

std::array<float, 6> nif_texture_matrix(const NifTextureTransform& t, const NifGeometryState::Texture* moved) {
    if (!t.enabled && !moved) return {1, 0, 0, 0, 1, 0};
    float tx = 0, ty = 0, turn = 0, sx = 1, sy = 1, cx = 0.5f, cy = 0.5f;  // what a controller starts from without one
    uint32_t method = 2;
    if (t.enabled) {
        tx = t.translation.u;
        ty = t.translation.v;
        turn = t.rotation;
        sx = t.scale.u;
        sy = t.scale.v;
        cx = t.center.u;
        cy = t.center.v;
        method = t.method;
    }
    if (moved) {
        tx = moved->move_u.value_or(tx);
        ty = moved->move_v.value_or(ty);
        turn = moved->turn.value_or(turn);
        sx = moved->scale_u.value_or(sx);
        sy = moved->scale_v.value_or(sy);
    }
    const float s = std::sin(turn), c = std::cos(turn);
    if (method == 1)  // as 3ds Max does it
        return {sx * c, sx * s, sx * (s * (ty - cy) - c * (tx + cx)) + cx,
                -sy * s, sy * c, sy * (c * (ty - cy) + s * (tx + cx)) + cy};
    if (method == 2)  // as Maya does it, whose v goes up
        return {sx * c, -sy * s, c * (tx - cx) + s * (1 - ty - cy) + cx,
                -sx * s, -sy * c, -s * (tx - cx) + c * (1 - ty - cy) + cy};
    return {sx * c, -sy * s, c * (tx - cx) - s * (ty - cy) + cx,
            sx * s, sy * c, s * (tx - cx) + c * (ty - cy) + cy};
}

} // namespace lu::assets
