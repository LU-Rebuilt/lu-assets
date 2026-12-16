#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace lu::assets {

// ============================================================================
// Field-level decoding of every NIF block type LU ships.
// ============================================================================
//
// nif_parse() keeps each block's raw bytes and fills typed views (NifNode, NifMesh, ...)
// for the blocks the engine-facing code uses. This layer is the complete picture: it
// decodes every field of every block, for both NIF versions in LU's files (20.2.0.8 and
// 20.3.0.9), into an ordered field tree. A block decodes only if its layout accounts for
// every byte of the block, and nif_encode_object() writes the tree back to the same
// bytes, so the tree is lossless and editable.
//
// Field names follow the NifSkope (nif.xml) naming, so a block can be compared against
// NifSkope field by field. Layouts were checked against the client's own loaders where
// nif.xml and LU disagree; see README.md ("Block layouts").

struct NifField;

// One decoded value. Scalars are int64_t (all integer, enum, flag, bool, ref and
// string-index fields) or float. Nested structures are a list of fields; arrays of
// structures are a list of values whose items are field lists. Long runs of plain
// numbers are kept packed: Floats for float arrays (vertices, normals, keys of
// basic float type), Bytes for byte arrays (pixel data, bone indices), Ints for
// integer arrays (refs, triangle and strip indices).
struct NifValue {
    using Fields = std::vector<NifField>;
    using List = std::vector<NifValue>;
    using Floats = std::vector<float>;
    using Bytes = std::vector<uint8_t>;
    using Ints = std::vector<int64_t>;
    std::variant<std::monostate, int64_t, float, Fields, List, Floats, Bytes, Ints> v;

    bool is_int() const { return std::holds_alternative<int64_t>(v); }
    int64_t as_int() const { return std::get<int64_t>(v); }
    float as_float() const { return std::get<float>(v); }
    const Fields& fields() const { return std::get<Fields>(v); }
    Fields& fields() { return std::get<Fields>(v); }
    const List& list() const { return std::get<List>(v); }
    const Floats& floats() const { return std::get<Floats>(v); }
    const Bytes& bytes() const { return std::get<Bytes>(v); }
    const Ints& ints() const { return std::get<Ints>(v); }
};

struct NifField {
    std::string name;
    NifValue value;
};

struct NifObject {
    std::string type;           // block type name, e.g. "NiTriShapeData"
    NifValue::Fields fields;    // in stream order, base-class fields first

    // First field with this name at the top level, or nullptr.
    const NifValue* find(std::string_view name) const;
};

// True if this file version is one nif_decode_object() has layouts for
// (20.2.0.8 and 20.3.0.9, the two versions in LU's files).
bool nif_object_version_supported(uint32_t version);

// True if nif_decode_object() has a layout for this block type.
bool nif_object_type_supported(std::string_view type);

// Decode one block. Throws NifError if the type or version has no layout, if the
// bytes run out, or if bytes are left over after the last field.
NifObject nif_decode_object(std::string_view type, std::span<const uint8_t> block,
                            uint32_t version);

// Encode a field tree back to block bytes. The tree must have the shape
// nif_decode_object() produces for this type and version (same fields in the same
// order); counts must agree with the arrays they size. Throws NifError otherwise.
std::vector<uint8_t> nif_encode_object(const NifObject& object, uint32_t version);

} // namespace lu::assets
