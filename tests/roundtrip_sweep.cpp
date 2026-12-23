// Round-trip sweep: parse -> write -> byte-compare every Gamebryo-format file under the
// given client roots. Exits nonzero if any file fails to parse or round-trip, making it
// suitable for CI once a client tree is available.
//
//   roundtrip_sweep <client-root> [<client-root>...]
//   roundtrip_sweep --list <file>
//
// --list reads "<ext>\t<path>" lines (ext with its dot, e.g. ".nif": the format to
// check the file as, whatever its own name) and prints one line per file:
// "<status>\t<ext>\t<path>\t<detail>", status being OK, PARSE, DIFF, SKIP, QUIRK or
// NOFORMAT. Used by the corpus harness (tests/corpus/corpus_roundtrip.py), which feeds
// every distinct file of the client history database through it.
//
// Formats: .nif/.kf/.etk (shared NIF container), .kfm, .settings, .luz, .lvl, .ast, .zal,
// .scm, .aud, .evc, .seq, .fcb, .gfx/.swf, .hfv, .nff, .pkg/.peb (Fork Particle), .paxml, .rgv, NDAudio*.dat (or ".ndaudio" in --list), .lutriggers, .pki, .dds, .tga, .raw (terrain), .psb, .sd0, .g/.g1/.g2
// (brick geometry), .hkx (binary packfile AND tagged binary — XML HKX is skipped, not
// round-tripped: zero real client files use it), .fsb (FMOD sound bank, full
// decrypt+parse+write+encrypt path), .fev (FMOD event project, FEV1 and RIFF variants), and
// ForkParticle effect scripts (content-sniffed under a plain ".txt" extension).

#include <cctype>

#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_writer.h"
#include "netdevil/database/fdb/fdb_reader.h"
#include "netdevil/database/fdb/fdb_writer.h"
#include "gamebryo/kfm/kfm_reader.h"
#include "gamebryo/kfm/kfm_writer.h"
#include "gamebryo/settings/settings_reader.h"
#include "gamebryo/settings/settings_writer.h"
#include "netdevil/archive/pk/pk_reader.h"
#include "netdevil/archive/pk/pk_writer.h"
#include "netdevil/archive/sd0/sd0_reader.h"
#include "netdevil/archive/sd0/sd0_writer.h"
#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"
#include "netdevil/zone/terrain/terrain_reader.h"
#include "netdevil/zone/terrain/terrain_writer.h"
#include "netdevil/zone/ast/ast_reader.h"
#include "netdevil/zone/ast/ast_writer.h"
#include "netdevil/zone/zal/zal_reader.h"
#include "netdevil/zone/zal/zal_writer.h"
#include "netdevil/zone/aud/aud_reader.h"
#include "netdevil/zone/aud/aud_writer.h"
#include "netdevil/audio/ndaudio/ndaudio_reader.h"
#include "netdevil/audio/ndaudio/ndaudio_writer.h"
#include "netdevil/audio/seq/seq_reader.h"
#include "netdevil/audio/seq/seq_writer.h"
#include "netdevil/zone/evc/evc_reader.h"
#include "netdevil/zone/evc/evc_writer.h"
#include "forkparticle/fcb/fcb_reader.h"
#include "forkparticle/fcb/fcb_writer.h"
#include "lego/brick_geometry/brick_connectivity.h"
#include "forkparticle/peb/peb_reader.h"
#include "forkparticle/peb/peb_writer.h"
#include "forkparticle/pkg/frkpkg_reader.h"
#include "forkparticle/pkg/frkpkg_writer.h"
#include "gamebryo/nff/nff_reader.h"
#include "gamebryo/nff/nff_writer.h"
#include "lego/paxml/paxml_reader.h"
#include "lego/paxml/paxml_writer.h"
#include "netdevil/gating/gating_reader.h"
#include "netdevil/gating/gating_writer.h"
#include "netdevil/zone/hfv/hfv_reader.h"
#include "netdevil/zone/hfv/hfv_writer.h"
#include "scaleform/gfx/gfx_content.h"
#include "scaleform/gfx/gfx_reader.h"
#include "scaleform/gfx/gfx_writer.h"
#include "netdevil/zone/lutriggers/lutriggers_reader.h"
#include "netdevil/zone/lutriggers/lutriggers_writer.h"
#include "netdevil/macros/scm/scm_reader.h"
#include "netdevil/macros/scm/scm_writer.h"
#include "netdevil/archive/pki/pki_reader.h"
#include "netdevil/archive/pki/pki_writer.h"
#include "microsoft/dds/dds_reader.h"
#include "microsoft/dds/dds_writer.h"
#include "microsoft/tga/tga_reader.h"
#include "microsoft/tga/tga_writer.h"
#include "forkparticle/psb/psb_reader.h"
#include "forkparticle/psb/psb_writer.h"
#include "forkparticle/effect/effect_reader.h"
#include "forkparticle/effect/effect_writer.h"
#include "lego/brick_geometry/brick_geometry_reader.h"
#include "lego/brick_geometry/brick_geometry_writer.h"
#include "common/xml/xml_doc.h"
#include "lego/lxfml/lxfml_reader.h"
#include "lego/lxfml/lxfml_writer.h"
#include "havok/unified/hkx_reader.h"
#include "havok/unified/hkx_writer.h"
#include "fmod/fsb/fsb_reader.h"
#include "fmod/fsb/fsb_writer.h"
#include "fmod/fev/fev_reader.h"
#include "fmod/fev/fev_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// Failure details kept per format: a few for the summary; all of them in --list mode,
// which reports every file.
size_t g_max_messages = 10;

std::vector<uint8_t> read_file(const fs::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return {};
    auto sz = f.tellg();
    f.seekg(0);
    std::vector<uint8_t> d(static_cast<size_t>(sz));
    f.read(reinterpret_cast<char*>(d.data()), sz);
    return d;
}

struct FormatStats {
    int ok = 0;
    int parse_fail = 0;
    int mismatch = 0;
    int skipped = 0; // wrong magic — mis-extensioned file (e.g. a DDS named .nif)
    int known_quirk = 0; // mismatch traced to a documented, unfixable source-file quirk
    std::vector<std::string> messages; // first few failure details
};

// The client ships a handful of mis-extensioned files (e.g. DDS textures named .nif).
// Only files whose leading bytes identify the expected container are round-tripped.
bool has_magic(const std::vector<uint8_t>& data, std::initializer_list<const char*> magics) {
    for (const char* m : magics) {
        size_t len = strlen(m);
        if (data.size() >= len && memcmp(data.data(), m, len) == 0) return true;
    }
    return false;
}

// First byte offset where the two buffers differ (or the shorter length).
size_t first_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) return i;
    }
    return n;
}

using RoundTripFunc = std::function<std::vector<uint8_t>(const std::vector<uint8_t>&)>;

// The 1.7.45 and 1.9.76 dumps' SD0 files were cut out of pack files with the start of what
// follows: the pack separator ff 00 00 dd 00, then part of the next file. Returns the size
// of the SD0 stream alone, or the whole size when there is no such tail.
size_t sd0_stream_size(const std::vector<uint8_t>& data) {
    static const uint8_t separator[] = {0xff, 0x00, 0x00, 0xdd, 0x00};
    size_t pos = 5;
    while (data.size() - pos >= 4) {
        uint32_t chunk = 0;
        memcpy(&chunk, data.data() + pos, 4);
        if (chunk > data.size() - pos - 4) break;
        pos += 4 + static_cast<size_t>(chunk);
    }
    const size_t n = std::min(data.size() - pos, sizeof separator);
    return n >= 2 && memcmp(data.data() + pos, separator, n) == 0 ? pos : data.size();
}

void check_file(const fs::path& path, const RoundTripFunc& round_trip, FormatStats& stats,
                std::initializer_list<const char*> magics) {
    auto data = read_file(path);
    if (data.empty()) return; // unreadable/empty — not a round-trip failure

    // Some client dumps (1.7.45, 0.179.12, leaks) ship individual files still
    // SD0-compressed on disk. Round-trip the decompressed payload — that's the actual
    // format file; SD0 itself is checked separately via the ".sd0" extension handler.
    if (data.size() >= 5 && memcmp(data.data(), "sd0\x01\xff", 5) == 0) {
        try {
            data.resize(sd0_stream_size(data));
            data = lu::assets::sd0_decompress(data);
        } catch (const std::exception& ex) {
            // The 1.7.45 / 0.179.12 dumps contain patcher-cache artifacts: several sd0
            // streams concatenated into one file (a second sd0 magic appears mid-file).
            // Those aren't single-format files, so they're skips, not format failures.
            stats.skipped++;
            if (stats.messages.size() < g_max_messages) {
                stats.messages.push_back("SKIP  " + path.string() +
                                         ": sd0 decompress failed (damaged copy: SD0 stream plus leftover bytes?): " +
                                         ex.what());
            }
            return;
        }
    }

    if (magics.size() > 0 && !has_magic(data, magics)) {
        stats.skipped++;
        if (stats.messages.size() < g_max_messages) {
            stats.messages.push_back("SKIP  " + path.string() + ": wrong magic (mis-extensioned)");
        }
        return;
    }

    std::vector<uint8_t> out;
    try {
        out = round_trip(data);
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        if (stats.messages.size() < g_max_messages) {
            stats.messages.push_back("PARSE " + path.string() + ": " + ex.what());
        }
        return;
    }

    if (out == data) {
        stats.ok++;
        return;
    }
    stats.mismatch++;
    if (stats.messages.size() < g_max_messages) {
        char buf[160];
        snprintf(buf, sizeof(buf), "DIFF  %s: size %zu -> %zu, first diff @ 0x%zx",
                 path.string().c_str(), data.size(), out.size(), first_diff(data, out));
        stats.messages.push_back(buf);
    }
}

// DDS: header parse + write must give the file back, and the file must hold all the
// surface data its header describes. A file cut short is a damaged copy that writes
// back fine (the payload is carried as-is): QUIRK, with the missing byte count.
void check_dds(const fs::path& path, const RoundTripFunc& round_trip, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;
    if (!has_magic(data, {"DDS "})) {
        check_file(path, round_trip, stats, {"DDS "}); // counts the SKIP
        return;
    }
    lu::assets::DdsFile dds;
    try {
        dds = lu::assets::dds_parse_header(data);
    } catch (const std::exception&) {
        check_file(path, round_trip, stats, {"DDS "}); // counts the PARSE
        return;
    }
    if (!dds.truncated()) {
        check_file(path, round_trip, stats, {"DDS "});
        return;
    }
    if (round_trip(data) != data) {
        check_file(path, round_trip, stats, {"DDS "}); // counts the DIFF
        return;
    }
    stats.known_quirk++;
    if (stats.messages.size() < g_max_messages) {
        stats.messages.push_back("QUIRK " + path.string() + ": file ends " +
                                 std::to_string(dds.surface_size - dds.file_data_size) +
                                 " bytes before the surface data its header describes");
    }
}

// FDB: byte for byte, except for the layout older than 0.185.20's (one known file,
// 0.179.12's), which fdb_write turns into the newer one: QUIRK when the tables come back
// the same.
void check_fdb(const fs::path& path, const RoundTripFunc& round_trip, FormatStats& stats) {
    const auto data = read_file(path);
    try {
        const auto tables = lu::assets::fdb_parse_full(data);
        const auto out = lu::assets::fdb_write(tables);
        if (out != data) {
            auto by_key = [](const std::vector<lu::assets::FdbTable>& ts) {
                std::vector<std::pair<std::string, std::map<lu::assets::FdbValue, std::vector<std::vector<lu::assets::FdbValue>>>>> all;
                for (const auto& t : ts) {
                    all.emplace_back();
                    all.back().first = t.name;
                    for (const auto& r : t.rows) all.back().second[r.fields.at(0)].push_back(r.fields);
                }
                return all;
            };
            if (out.size() == data.size() && by_key(lu::assets::fdb_parse_full(out)) == by_key(tables)) {
                stats.known_quirk++;
                if (stats.messages.size() < g_max_messages) {
                    stats.messages.push_back("QUIRK " + path.string() + ": older layout, written in the newer one");
                }
                return;
            }
        }
    } catch (const std::exception&) {
        // check_file reports it
    }
    check_file(path, round_trip, stats, {});
}

std::string lower_ext(const fs::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}

// .settings has no magic, but every known file starts with its version string as
// u8(5) + "2.3.0" or "2.2.2" — distinctive enough to identify entries inside PK
// archives, which index by path CRC and carry no filenames.
bool sniff_settings(const std::vector<uint8_t>& d) {
    return d.size() >= 6 && d[0] == 5 &&
           (memcmp(d.data() + 1, "2.3.0", 5) == 0 || memcmp(d.data() + 1, "2.2.2", 5) == 0);
}

// Standalone .sd0 files: decompress then recompress and compare against the original
// bytes directly (not the decompressed payload — that's a different format entirely and
// gets its own extension's round-trip check once unwrapped by check_file below).
void check_sd0(const fs::path& path, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;
    if (!lu::assets::sd0_is_compressed(data)) {
        stats.skipped++;
        return;
    }

    std::vector<uint8_t> out;
    try {
        auto decompressed = lu::assets::sd0_decompress(data);
        out = lu::assets::sd0_compress(decompressed);
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        if (stats.messages.size() < g_max_messages) {
            stats.messages.push_back("PARSE " + path.string() + ": " + ex.what());
        }
        return;
    }

    if (out == data) {
        stats.ok++;
        return;
    }
    stats.mismatch++;
    if (stats.messages.size() < g_max_messages) {
        char buf[160];
        snprintf(buf, sizeof(buf), "DIFF  %s: size %zu -> %zu, first diff @ 0x%zx",
                 path.string().c_str(), data.size(), out.size(), first_diff(data, out));
        stats.messages.push_back(buf);
    }
}

// Standalone .fsb files: decrypt (all LU FSBs are encrypted), parse, write, then
// re-encrypt and compare against the original on-disk bytes. The audio sample data
// isn't modeled on FsbFile, so fsb_write needs the decrypted buffer to slice it from;
// the full path exercises decrypt + parse + write + encrypt end to end.
void check_fsb(const fs::path& path, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;

    std::vector<uint8_t> dec = data;
    // Live FSBs use one key, pre-release ones another (FSB_KNOWN_KEYS).
    std::string key(lu::assets::fsb_decrypt_any(dec));
    bool was_encrypted = !key.empty();

    std::vector<uint8_t> out;
    try {
        auto fsb = lu::assets::fsb_parse(dec);
        auto out_dec = lu::assets::fsb_write(fsb, dec);
        out = was_encrypted ? lu::assets::fsb_encrypt(out_dec, key) : std::move(out_dec);
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        if (stats.messages.size() < g_max_messages) {
            stats.messages.push_back("PARSE " + path.string() + ": " + ex.what());
        }
        return;
    }

    if (out == data) {
        stats.ok++;
        return;
    }
    stats.mismatch++;
    if (stats.messages.size() < g_max_messages) {
        char buf[160];
        snprintf(buf, sizeof(buf), "DIFF  %s: size %zu -> %zu, first diff @ 0x%zx",
                 path.string().c_str(), data.size(), out.size(), first_diff(data, out));
        stats.messages.push_back(buf);
    }
}

// .hkx ships in three format variants sharing one extension: binary packfile (magic
// 0x57E0E057 0x10C0C010) and tagged binary (magic 0xCAB00D1E 0xD011FACE) are both
// round-tripped here via the unified hkx_parse()/hkx_write() dispatcher (see
// src/havok/unified/), which itself detects which of the two a file is — the sweep
// tool doesn't sniff magic bytes itself. XML HKX is out of scope for this project
// (zero real client files use it); hkx_parse() throws HkxFormatError for it (or
// anything else unrecognized), which this treats as a skip rather than a failure,
// since it's an intentional scope boundary, not a real-file round-trip bug. That
// "identify by magic, skip non-matching, round-trip the rest" shape doesn't fit the
// generic check_file() dispatcher (which mismatches, rather than skips, on wrong magic
// when an extension maps 1:1 to a format), so — like check_sd0() above — .hkx gets its
// own function.
void check_hkx(const fs::path& path, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;

    std::vector<uint8_t> out;
    try {
        auto hkx = lu::assets::hkx_parse(data);
        out = lu::assets::hkx_write(hkx);
    } catch (const lu::assets::HkxFormatError&) {
        stats.skipped++; // XML HKX, or anything else unrecognized — out of scope.
        return;
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        if (stats.messages.size() < g_max_messages) {
            stats.messages.push_back("PARSE " + path.string() + ": " + ex.what());
        }
        return;
    }

    if (out == data) {
        stats.ok++;
        return;
    }
    stats.mismatch++;
    if (stats.messages.size() < g_max_messages) {
        char buf[160];
        snprintf(buf, sizeof(buf), "DIFF  %s: size %zu -> %zu, first diff @ 0x%zx",
                 path.string().c_str(), data.size(), out.size(), first_diff(data, out));
        stats.messages.push_back(buf);
    }
}

// Lossless XML tree: parse -> write must give back every byte.
void check_xml_dom(const fs::path& path, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;
    // SD0-compressed copies: check the content, as check_file does.
    if (data.size() >= 5 && memcmp(data.data(), "sd0\x01\xff", 5) == 0) {
        try {
            data.resize(sd0_stream_size(data));
            data = lu::assets::sd0_decompress(data);
        } catch (const std::exception& ex) {
            stats.skipped++;
            if (stats.messages.size() < g_max_messages)
                stats.messages.push_back("SKIP  " + path.string() + ": sd0 decompress failed: " + ex.what());
            return;
        }
    }
    std::string out;
    try {
        out = lu::assets::xml_write(lu::assets::xml_parse(data));
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        if (stats.messages.size() < g_max_messages)
            stats.messages.push_back("PARSE " + path.string() + ": " + ex.what());
        return;
    }
    if (out.size() == data.size() && memcmp(out.data(), data.data(), data.size()) == 0) {
        stats.ok++;
        return;
    }
    stats.mismatch++;
    if (stats.messages.size() < g_max_messages)
        stats.messages.push_back("DIFF  " + path.string() + ": XML tree did not give back the same bytes");
}

// LXFML: the typed reader must hold everything in the file (LxfmlFile::unmodeled
// empty), and writing and reading back must give the same model. lxfml_write
// regenerates the XML, so a file written in another style (float spelling, attribute
// order, indentation) comes back with the same content but different bytes: QUIRK.
// Byte-exact editing goes through the lossless XML tree (checked as ".lxfml(xml)").
void check_lxfml(const fs::path& path, FormatStats& stats) {
    auto data = read_file(path);
    if (data.empty()) return;
    auto note = [&](const std::string& m) {
        if (stats.messages.size() < g_max_messages) stats.messages.push_back(m);
    };

    lu::assets::LxfmlFile lxfml;
    std::string out_str;
    try {
        lxfml = lu::assets::lxfml_parse(data);
        out_str = lu::assets::lxfml_write(lxfml);
    } catch (const std::exception& ex) {
        stats.parse_fail++;
        note("PARSE " + path.string() + ": " + ex.what());
        return;
    }
    // Stray text between elements (two hand-edited files carry a lone "\\") has no
    // place in the model; anything else unmodeled is a gap in the reader.
    bool only_text = !lxfml.unmodeled.empty();
    for (const auto& u : lxfml.unmodeled)
        if (!u.ends_with(" text")) only_text = false;
    if (only_text) {
        stats.known_quirk++;
        note("QUIRK " + path.string() + ": stray text dropped: " + lxfml.unmodeled[0]);
        return;
    }
    if (!lxfml.unmodeled.empty()) {
        stats.mismatch++;
        std::string list;
        for (size_t i = 0; i < lxfml.unmodeled.size() && i < 4; ++i)
            list += (i ? ", " : "") + lxfml.unmodeled[i];
        if (lxfml.unmodeled.size() > 4) list += ", ... (" + std::to_string(lxfml.unmodeled.size()) + ")";
        note("DIFF  " + path.string() + ": not in the typed model: " + list);
        return;
    }
    if (out_str.size() == data.size() && memcmp(out_str.data(), data.data(), data.size()) == 0) {
        stats.ok++;
        return;
    }
    lu::assets::LxfmlFile again;
    try {
        std::vector<uint8_t> out(out_str.begin(), out_str.end());
        again = lu::assets::lxfml_parse(out);
    } catch (const std::exception& ex) {
        stats.mismatch++;
        note("DIFF  " + path.string() + ": written file does not parse: " + ex.what());
        return;
    }
    // Ignore the whole-file line ending only; everything else must survive.
    again.uses_double_cr_line_endings = lxfml.uses_double_cr_line_endings;
    if (again == lxfml) {
        stats.known_quirk++;
        return;
    }
    stats.mismatch++;
    note("DIFF  " + path.string() + ": content changed by write and read back");
}

// Round-trip every Gamebryo-format entry inside a .pk archive. Entries are identified by
// magic (no filenames in the pack index); non-Gamebryo entries (textures, scripts, ...)
// are simply not counted. Comparison target is the extracted (SD0-decompressed) bytes —
// i.e. the actual Gamebryo file, as the client itself sees it.
void check_pk(const fs::path& pk_path,
              const RoundTripFunc& nif_rt, const RoundTripFunc& kfm_rt,
              const RoundTripFunc& settings_rt,
              std::map<std::string, FormatStats>& stats) {
    auto file_data = read_file(pk_path);
    if (file_data.empty()) return;

    // The archive itself: parse, write back, and check what the client relies
    // on: every record's stored bytes match its MD5, and the records are
    // sorted and linked into the client's search tree.
    std::unique_ptr<lu::assets::PkArchive> archive;
    {
        auto& st = stats[".pk"];
        auto fail = [&](const char* kind, const std::string& why) {
            (std::string(kind) == "PARSE" ? st.parse_fail : st.mismatch)++;
            if (st.messages.size() < g_max_messages) st.messages.push_back(std::string(kind) + " " + pk_path.string() + ": " + why);
        };
        try {
            archive = std::make_unique<lu::assets::PkArchive>(file_data);
            lu::assets::PkFile pk = lu::assets::pk_parse(file_data);
            std::string problem;
            if (lu::assets::pk_write(pk) != file_data) problem = "write-back differs";
            for (size_t i = 0; i < pk.records.size() && problem.empty(); ++i) {
                const auto& r = pk.records[i];
                char md5[32];
                lu::assets::pk_md5_hex(pk.stored[i], md5);
                if (std::memcmp(md5, (r.is_compressed & 0xFF) ? r.compressed_hash : r.uncompressed_hash, 32) != 0)
                    problem = "record " + std::to_string(i) + " MD5 does not match its stored bytes";
            }
            lu::assets::PkFile linked = pk;
            lu::assets::pk_link_tree(linked);
            for (size_t i = 0; i < pk.records.size() && problem.empty(); ++i)
                if (pk.records[i].crc != linked.records[i].crc || pk.records[i].lower_crc != linked.records[i].lower_crc ||
                    pk.records[i].upper_crc != linked.records[i].upper_crc)
                    problem = "record " + std::to_string(i) + " is not where the client's search tree puts it";
            if (problem.empty()) st.ok++;
            else fail("DIFF", problem);
        } catch (const std::exception& ex) {
            fail("PARSE", ex.what());
            if (!archive) return;
        }
    }

    for (size_t i = 0; i < archive->entry_count(); ++i) {
        std::vector<uint8_t> data;
        try {
            data = archive->extract(i);
        } catch (const std::exception& ex) {
            auto& st = stats["pk:(entry)"];
            st.parse_fail++;
            if (st.messages.size() < g_max_messages)
                st.messages.push_back("PARSE " + pk_path.string() + "[entry " + std::to_string(i) + "]: " + ex.what());
            continue;
        }

        const char* fmt = nullptr;
        if (has_magic(data, {"Gamebryo File Format", "NetImmerse File Format"})) {
            fmt = "pk:nif-container";
        } else if (has_magic(data, {";Gamebryo KFM File Version"})) {
            fmt = "pk:.kfm";
        } else if (sniff_settings(data)) {
            fmt = "pk:.settings";
        } else {
            continue;
        }

        auto& st = stats[fmt];
        const RoundTripFunc& rt = fmt == std::string("pk:.kfm") ? kfm_rt
                                : fmt == std::string("pk:.settings") ? settings_rt
                                : nif_rt;
        std::vector<uint8_t> out;
        try {
            out = rt(data);
        } catch (const std::exception& ex) {
            st.parse_fail++;
            if (st.messages.size() < g_max_messages) {
                st.messages.push_back("PARSE " + pk_path.string() + "[entry " +
                                      std::to_string(i) + "]: " + ex.what());
            }
            continue;
        }
        if (out == data) {
            st.ok++;
        } else {
            st.mismatch++;
            if (st.messages.size() < g_max_messages) {
                char buf[200];
                snprintf(buf, sizeof(buf), "DIFF  %s[entry %zu]: size %zu -> %zu, first diff @ 0x%zx",
                         pk_path.string().c_str(), i, data.size(), out.size(),
                         first_diff(data, out));
                st.messages.push_back(buf);
            }
        }
    }
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        fprintf(stderr, "usage: roundtrip_sweep <client-root> [<client-root>...]\n");
        return 2;
    }

    const RoundTripFunc nif_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::nif_write(lu::assets::nif_parse(d));
    };
    const RoundTripFunc fdb_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::fdb_write(lu::assets::fdb_parse_full(d));
    };
    const RoundTripFunc kfm_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::kfm_write(lu::assets::kfm_parse(d));
    };
    const RoundTripFunc settings_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::settings_write(lu::assets::settings_parse(d));
    };
    const RoundTripFunc luz_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::luz_write(lu::assets::luz_parse(d));
    };
    const RoundTripFunc lvl_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::lvl_write(lu::assets::lvl_parse(d));
    };
    const RoundTripFunc terrain_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::terrain_write(lu::assets::terrain_parse(d));
    };
    const RoundTripFunc ast_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::ast_write(lu::assets::ast_parse(d));
    };
    const RoundTripFunc zal_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::zal_write(lu::assets::zal_parse(d));
    };
    const RoundTripFunc scm_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::scm_write(lu::assets::scm_parse(d));
    };
    const RoundTripFunc aud_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::aud_write(lu::assets::aud_parse(d));
    };
    // NDAudioMixer.dat / NDAudioMetaEvents.dat share a bare version header, so the
    // format is told by trying the mixer layout first (both parsers demand the
    // records end exactly at end of file).
    const RoundTripFunc ndaudio_rt = [](const std::vector<uint8_t>& d) {
        try {
            return lu::assets::ndmixer_write(lu::assets::ndmixer_parse(d));
        } catch (const lu::assets::NdAudioError&) {
            return lu::assets::ndmetaevents_write(lu::assets::ndmetaevents_parse(d));
        }
    };
    const RoundTripFunc seq_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::seq_write(lu::assets::seq_parse(d));
    };
    const RoundTripFunc evc_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::evc_write(lu::assets::evc_parse(d));
    };
    const RoundTripFunc fcb_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::fcb_write(lu::assets::fcb_parse(d));
    };
    const RoundTripFunc hfv_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::hfv_write(lu::assets::hfv_parse(d));
    };
    const RoundTripFunc nff_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::nff_write(lu::assets::nff_parse(d));
    };
    const RoundTripFunc peb_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::peb_write(lu::assets::peb_parse(d));
    };
    const RoundTripFunc pkg_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::frkpkg_write(lu::assets::frkpkg_parse(d));
    };
    // Laid out by hand, so only the content can come back: the written file must read as
    // the same model, with nothing left out. The text itself is checked as an XML tree.
    const RoundTripFunc paxml_rt = [](const std::vector<uint8_t>& d) {
        const auto f = lu::assets::paxml_parse(d);
        const bool same = f.unmodeled.empty() && lu::assets::paxml_parse(lu::assets::paxml_write(f)).bags == f.bags;
        return same ? d : std::vector<uint8_t>{};
    };
    const RoundTripFunc gating_rt = [](const std::vector<uint8_t>& d) {
        const auto f = lu::assets::gating_parse(d);
        const bool same = f.unmodeled.empty() && lu::assets::gating_parse(lu::assets::gating_write(f)).groups == f.groups;
        return same ? d : std::vector<uint8_t>{};
    };
    const RoundTripFunc gfx_rt = [](const std::vector<uint8_t>& d) {
        auto movie = lu::assets::gfx_parse(d);
        // Every record that can be edited encodes back to its tag.
        const auto content = lu::assets::gfx_content(movie);
        auto same = [&](const auto& records) {
            for (const auto& r : records)
                if (lu::assets::gfx_encode(r.value) != lu::assets::gfx_tag_at(movie, r.path).data)
                    throw std::runtime_error("GFX: a tag changes when it is encoded again");
        };
        same(content.images);
        same(content.gradients);
        same(content.texts);
        same(content.exports);
        same(content.imports);
        for (const auto& s : content.scripts) {
            const auto tag = lu::assets::gfx_tag_at(movie, s.path);
            if (lu::assets::gfx_with_pool(tag.type, tag.data, s.value.pool) != tag.data)
                throw std::runtime_error("GFX: a script changes when its strings are encoded again");
        }
        return lu::assets::gfx_write(movie);
    };
    const RoundTripFunc lutriggers_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::lutriggers_write(lu::assets::lutriggers_parse(d));
    };
    const RoundTripFunc pki_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::pki_write(lu::assets::pki_parse(d));
    };
    const RoundTripFunc dds_rt = [](const std::vector<uint8_t>& d) {
        auto dds = lu::assets::dds_parse_header(d);
        std::span<const uint8_t> payload(d.data() + 128, d.size() - 128);
        return lu::assets::dds_write(dds, payload);
    };
    const RoundTripFunc tga_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::tga_write(lu::assets::tga_parse(d));
    };
    const RoundTripFunc psb_rt = [](const std::vector<uint8_t>& d) {
        std::span<const uint8_t> span(d.data(), d.size());
        return lu::assets::psb_write(lu::assets::psb_parse(span));
    };
    const RoundTripFunc effect_rt = [](const std::vector<uint8_t>& d) {
        std::string text(reinterpret_cast<const char*>(d.data()), d.size());
        std::string out = lu::assets::effect_write(lu::assets::effect_parse(text));
        return std::vector<uint8_t>(out.begin(), out.end());
    };
    const RoundTripFunc brick_geom_rt = [](const std::vector<uint8_t>& d) {
        auto g = lu::assets::brick_geometry_parse(d);
        // The connectivity faces are kept as bytes; decoding and encoding them must give
        // the same bytes too.
        if (g.has_connectivity_faces)
            lu::assets::brick_set_connectivity_faces(g, lu::assets::brick_connectivity_faces(g));
        return lu::assets::brick_geometry_write(g);
    };
    const RoundTripFunc fev_rt = [](const std::vector<uint8_t>& d) {
        return lu::assets::fev_write(lu::assets::fev_parse(d));
    };

    struct Handler {
        const RoundTripFunc* fn;
        std::initializer_list<const char*> magics;
    };
    const std::map<std::string, Handler> handlers = {
        {".nif", {&nif_rt, {"Gamebryo File Format", "NetImmerse File Format"}}},
        {".kf", {&nif_rt, {"Gamebryo File Format", "NetImmerse File Format"}}},
        {".etk", {&nif_rt, {"Gamebryo File Format", "NetImmerse File Format"}}},
        {".fdb", {&fdb_rt, {}}},
        {".kfm", {&kfm_rt, {";Gamebryo KFM File Version"}}},
        {".settings", {&settings_rt, {}}}, // Animation Tool project file; no magic
        {".luz", {&luz_rt, {}}},
        {".lvl", {&lvl_rt, {}}},
        {".ast", {&ast_rt, {}}},
        {".zal", {&zal_rt, {}}},
        {".scm", {&scm_rt, {}}},
        {".aud", {&aud_rt, {}}},
        {".evc", {&evc_rt, {}}},
        {".seq", {&seq_rt, {}}},
        {".fcb", {&fcb_rt, {}}},
        {".gfx", {&gfx_rt, {}}},
        {".swf", {&gfx_rt, {}}},
        {".hfv", {&hfv_rt, {}}},
        {".nff", {&nff_rt, {}}},
        {".pkg", {&pkg_rt, {}}},
        {".peb", {&peb_rt, {}}},
        {".paxml", {&paxml_rt, {}}},
        {".rgv", {&gating_rt, {}}},
        // NDAudio tables; ".dat" files are only checked when named NDAudio*.dat
        // (see dispatch), ".ndaudio" is for --list callers that know the format.
        {".ndaudio", {&ndaudio_rt, {}}},
        {".lutriggers", {&lutriggers_rt, {}}},
        {".pki", {&pki_rt, {}}},
        {".dds", {&dds_rt, {"DDS "}}},
        {".tga", {&tga_rt, {}}},
        // .raw is only the terrain format under maps/ — other .raw files (if any) are
        // unrelated binary blobs, so scope by path in the walk below.
        {".raw", {&terrain_rt, {}}},
        {".psb", {&psb_rt, {}}},
        {".g", {&brick_geom_rt, {}}},
        {".g1", {&brick_geom_rt, {}}},
        {".g2", {&brick_geom_rt, {}}},
        {".g0", {&brick_geom_rt, {}}},
        {".g3", {&brick_geom_rt, {}}},
        {".g4", {&brick_geom_rt, {}}},
        {".g5", {&brick_geom_rt, {}}},
        {".g6", {&brick_geom_rt, {}}},
        {".g7", {&brick_geom_rt, {}}},
        {".g8", {&brick_geom_rt, {}}},
        // FMOD event projects: both the flat FEV1 variant and the RIFF-wrapped
        // variant (FMOD Designer 4.45) round-trip through the same fev_parse/
        // fev_write dispatch. Accept both magics so RIFF .fev files aren't skipped
        // as mis-extensioned.
        {".fev", {&fev_rt, {"FEV1", "RIFF"}}},
    };

    std::map<std::string, FormatStats> stats;
    // Checks one file as the format of `ext`; false when no format applies.
    auto dispatch = [&](const fs::path& path, const std::string& ext) -> bool {
        if (ext == ".pk") {
            check_pk(path, nif_rt, kfm_rt, settings_rt, stats);
            return true;
        }
        if (ext == ".sd0") {
            check_sd0(path, stats[".sd0"]);
            return true;
        }
        // XML formats: the lossless tree first, then the format's own reader.
        if (ext == ".xml") {
            check_xml_dom(path, stats[".xml"]);
            return true;
        }
        if (ext == ".lxfml" || ext == ".lutriggers" || ext == ".aud" || ext == ".evc" ||
            ext == ".hfv" || ext == ".paxml" || ext == ".rgv")
            check_xml_dom(path, stats[ext + "(xml)"]);
        if (ext == ".lxfml") {
            check_lxfml(path, stats[".lxfml"]);
            return true;
        }
        if (ext == ".hkx" || ext == ".hkt") {   // .hkt: a zone's Havok AI navmesh
            check_hkx(path, stats[".hkx"]);
            return true;
        }
        if (ext == ".fsb") {
            check_fsb(path, stats[".fsb"]);
            return true;
        }
        // ForkParticle effect scripts ship as plain ".txt" (no distinguishing
        // extension) — identify by the "EMITTERNAME:" prefix every real sample starts
        // with, same sniff pk_viewer's detectFile() uses.
        if (ext == ".txt") {
            auto data = read_file(path);
            if (data.size() >= 12 &&
                memcmp(data.data(), "EMITTERNAME:", 12) == 0) {
                check_file(path, effect_rt, stats[".effect(.txt)"], {});
                return true;
            }
            return false;
        }
        if (ext == ".dat") {
            std::string name = path.filename().string();
            for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (name.rfind("ndaudio", 0) != 0) return false;
            check_file(path, ndaudio_rt, stats[".ndaudio"], {});
            return true;
        }
        if (ext == ".dds") {
            check_dds(path, dds_rt, stats[".dds"]);
            return true;
        }
        if (ext == ".fdb") {
            check_fdb(path, fdb_rt, stats[".fdb"]);
            return true;
        }
        auto it = handlers.find(ext);
        if (it == handlers.end()) return false;
        if (ext == ".raw" && path.string().find("maps") == std::string::npos) {
            return false; // non-terrain .raw
        }
        check_file(path, *it->second.fn, stats[ext], it->second.magics);
        return true;
    };

    if (argc == 3 && std::string(argv[1]) == "--list") {
        g_max_messages = static_cast<size_t>(-1);
        std::ifstream list(argv[2]);
        std::string line;
        while (std::getline(list, line)) {
            size_t tab = line.find('\t');
            if (tab == std::string::npos) continue;
            std::string ext = line.substr(0, tab);
            fs::path path = line.substr(tab + 1);
            // The format's counters before and after say what happened to the file.
            std::map<std::string, std::tuple<int, int, int, int, int, size_t>> before;
            for (const auto& [k, st] : stats)
                before[k] = {st.ok, st.parse_fail, st.mismatch, st.skipped, st.known_quirk, st.messages.size()};
            const char* status = "NOFORMAT";
            std::string detail;
            if (dispatch(path, ext)) {
                status = "NONE";   // e.g. an empty file
                // The worst result over every check the file went through (a
                // .pk has its own check and one per entry): one failure is not
                // hidden by another check's OK.
                int worst = 0;  // 1 OK, 2 QUIRK, 3 SKIP, 4 DIFF, 5 PARSE
                static const char* names[] = {"NONE", "OK", "QUIRK", "SKIP", "DIFF", "PARSE"};
                for (const auto& [k, st] : stats) {
                    auto [ok, pf, mm, sk, kq, nm] = before.count(k) ? before[k] : std::tuple<int, int, int, int, int, size_t>{};
                    const int r = st.parse_fail > pf ? 5 : st.mismatch > mm ? 4 : st.skipped > sk ? 3
                                : st.known_quirk > kq ? 2 : st.ok > ok ? 1 : 0;
                    if (r > worst) {
                        worst = r;
                        detail = st.messages.size() > nm ? st.messages.back() : std::string();
                    }
                }
                status = names[worst];
            }
            for (char& c : detail) if (c == '\t' || c == '\n') c = ' ';
            printf("%s\t%s\t%s\t%s\n", status, ext.c_str(), path.string().c_str(), detail.c_str());
            fflush(stdout);
        }
        return 0;
    }

    for (int i = 1; i < argc; ++i) {
        fs::path root(argv[i]);
        if (!fs::exists(root)) {
            fprintf(stderr, "skipping missing root: %s\n", argv[i]);
            continue;
        }
        for (const auto& e : fs::recursive_directory_iterator(
                 root, fs::directory_options::skip_permission_denied)) {
            if (!e.is_regular_file()) continue;
            dispatch(e.path(), lower_ext(e.path()));
        }
    }

    int total_bad = 0;
    printf("%-10s %10s %12s %10s %8s %12s\n", "format", "ok", "parse-fail", "mismatch",
           "skipped", "known-quirk");
    for (const auto& [ext, st] : stats) {
        printf("%-10s %10d %12d %10d %8d %12d\n", ext.c_str(), st.ok, st.parse_fail,
               st.mismatch, st.skipped, st.known_quirk);
        total_bad += st.parse_fail + st.mismatch;
    }
    for (const auto& [ext, st] : stats) {
        for (const auto& msg : st.messages) {
            printf("  %s\n", msg.c_str());
        }
    }
    printf(total_bad == 0 ? "\nAll files round-trip byte-identical.\n"
                          : "\n%d file(s) failed.\n", total_bad);
    return total_bad == 0 ? 0 : 1;
}
