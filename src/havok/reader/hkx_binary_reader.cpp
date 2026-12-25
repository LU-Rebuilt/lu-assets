// Binary packfile physics and scene object extraction.
//
// Every member is located by name through the class layouts of the file's own
// Havok version (havok/classes), so the same code reads 4.5, 5.1, 6.5, 7.0 and
// 7.1 files. Members a version does not have are left at their defaults.
// Pointers are resolved through the data section's local and global fixups.

#include "havok/reader/hkx_reader.h"
#include "havok/classes/hk_ufloat8.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Hkx {

using lu::assets::havok::HkClass;
using lu::assets::havok::HkMember;
using lu::assets::havok::HkType;

namespace {
constexpr uint32_t kNull = 0xFFFFFFFF;
constexpr int kMaxShapeDepth = 32;
} // namespace

// ---------------------------------------------------------------------------
// Member access
// ---------------------------------------------------------------------------

const HkClass* HkxFile::ClassAt(uint32_t objectOffset) const {
	auto it = m_ObjectClassDefs.find(objectOffset);
	return it == m_ObjectClassDefs.end() ? nullptr : it->second;
}

HkxFile::FieldRef HkxFile::FieldOf(const HkClass* cls, uint32_t base, std::string_view path) const {
	if (!cls || !m_Registry) return {};
	auto ref = m_Registry->FindMember(*cls, path);
	if (!ref) return {};
	return {base + ref.offset, ref.member};
}

HkxFile::FieldRef HkxFile::Field(uint32_t objectOffset, std::string_view path) const {
	return FieldOf(ClassAt(objectOffset), objectOffset, path);
}

bool HkxFile::Fits(const FieldRef& f) const {
	return f && static_cast<size_t>(f.at) + f.member->size <= m_DataSectionSize;
}

int64_t HkxFile::ReadInt(const FieldRef& f, int64_t fallback) const {
	if (!Fits(f)) return fallback;
	const uint8_t* p = m_DataSection + f.at;
	HkType t = f.member->type == HkType::Zero ? f.member->subtype : f.member->type;
	bool isSigned = t == HkType::Int8 || t == HkType::Int16 || t == HkType::Int32 || t == HkType::Int64;
	// Enum/flags storage, ZERO (never-saved) members and cArrays: the first
	// element, at the storage width the layout gave the member.
	uint32_t width = f.member->size / std::max<uint32_t>(1, f.member->c_array_size);
	switch (width) {
	case 1: return isSigned ? static_cast<int64_t>(static_cast<int8_t>(p[0])) : p[0];
	case 2: { uint16_t v; std::memcpy(&v, p, 2); return isSigned ? static_cast<int16_t>(v) : v; }
	case 4: { uint32_t v; std::memcpy(&v, p, 4); return isSigned ? static_cast<int32_t>(v) : v; }
	case 8: { int64_t v; std::memcpy(&v, p, 8); return v; }
	default: return fallback;
	}
}

float HkxFile::ReadReal(const FieldRef& f, float fallback) const {
	if (!Fits(f)) return fallback;
	const uint8_t* p = m_DataSection + f.at;
	switch (f.member->type) {
	case HkType::Real:
		return ReadFloat(p);
	case HkType::Half:
	case HkType::Struct: {
		// hkHalf (a Half member from 7.0, a struct of one int16 in 6.5) keeps the
		// top 16 bits of an IEEE float: gravityFactor 1.0 is saved as 0x3F80.
		if (f.member->size != 2) return fallback;
		uint16_t h = ReadU16(p);
		uint32_t bits = static_cast<uint32_t>(h) << 16;
		float v;
		std::memcpy(&v, &bits, 4);
		return v;
	}
	default:
		return static_cast<float>(ReadInt(f, static_cast<int64_t>(fallback)));
	}
}

Vector4 HkxFile::ReadVec(const FieldRef& f, uint32_t index) const {
	if (!f || f.member->size < (index + 1) * 16) return {};
	FieldRef e{f.at + index * 16, f.member};
	if (static_cast<size_t>(e.at) + 16 > m_DataSectionSize) return {};
	return ReadVector4(m_DataSection + e.at);
}

Quaternion HkxFile::ReadQuatField(const FieldRef& f) const {
	if (!Fits(f) || f.member->size < 16) return {};
	return ReadQuat(m_DataSection + f.at);
}

Transform HkxFile::ReadTransformField(const FieldRef& f) const {
	if (!Fits(f) || f.member->size < 64) return {};
	return ReadTransform(m_DataSection + f.at);
}

uint32_t HkxFile::ReadPtr(const FieldRef& f) const {
	if (!Fits(f)) return kNull;
	return ResolvePointer(f.at);
}

std::string HkxFile::ReadStr(const FieldRef& f) const {
	if (!Fits(f)) return "";
	return ResolveString(f.at);
}

HkxFile::ArrayRef HkxFile::ReadArray(const FieldRef& f) const {
	ArrayRef a;
	if (!Fits(f)) return a;
	switch (f.member->type) {
	case HkType::Array:       // {data, size, capacityAndFlags}
	case HkType::SimpleArray: // {data, size}
		a.count = ReadU32(m_DataSection + f.at + 4);
		a.data = a.count ? ResolveLocalPointer(f.at) : kNull;
		a.stride = m_Registry->ElementSize(*f.member);
		if (f.member->subtype == HkType::Struct) a.elementClass = m_Registry->MemberClass(*f.member);
		break;
	case HkType::HomogeneousArray: // {class, data, size}; the stride comes from the class
		a.count = ReadU32(m_DataSection + f.at + 8);
		a.data = a.count ? ResolveLocalPointer(f.at + 4) : kNull;
		break;
	default:
		return a;
	}
	if (a.data == kNull) a.count = 0;
	if (a.count && a.stride &&
		static_cast<uint64_t>(a.data) + static_cast<uint64_t>(a.count) * a.stride > m_DataSectionSize) {
		a.count = 0;
		a.data = kNull;
	}
	return a;
}

std::vector<uint16_t> HkxFile::ReadU16Array(const FieldRef& f) const {
	std::vector<uint16_t> out;
	ArrayRef a = ReadArray(f);
	if (a.stride != 2) return out;
	out.reserve(a.count);
	for (uint32_t i = 0; i < a.count; i++) out.push_back(ReadU16(m_DataSection + a.data + i * 2));
	return out;
}

std::vector<uint8_t> HkxFile::ReadU8Array(const FieldRef& f) const {
	std::vector<uint8_t> out;
	ArrayRef a = ReadArray(f);
	if (a.stride != 1) return out;
	out.assign(m_DataSection + a.data, m_DataSection + a.data + a.count);
	return out;
}

// ---------------------------------------------------------------------------
// Shapes
// ---------------------------------------------------------------------------

void HkxFile::ReadShapeCommon(ShapeInfo& info, uint32_t offset) {
	info.userData = static_cast<uint32_t>(ReadInt(Field(offset, "userData")));
	info.shapeTypeEnum = static_cast<uint32_t>(ReadInt(Field(offset, "type")));
	info.radius = ReadReal(Field(offset, "radius"));
	// hkpShapeCollection (absent members keep their defaults: 4.5/5.1 have no collectionType)
	if (auto f = Field(offset, "disableWelding")) info.disableWelding = ReadInt(f) != 0;
	if (auto f = Field(offset, "collectionType")) info.collectionType = static_cast<uint8_t>(ReadInt(f));
}

ShapeInfo HkxFile::ReadShape(uint32_t offset, int depth) {
	ShapeInfo info;
	info.dataOffset = offset;
	if (depth > kMaxShapeDepth) return info;

	auto classIt = m_ObjectClasses.find(offset);
	if (classIt == m_ObjectClasses.end()) return info;
	info.className = classIt->second;
	info.type = ClassifyShape(info.className);
	if (info.type == ShapeType::Unknown || offset >= m_DataSectionSize) return info;

	ReadShapeCommon(info, offset);

	auto readChild = [&](std::string_view path) {
		uint32_t child = ReadPtr(Field(offset, path));
		if (child != kNull) info.children.push_back(ReadShape(child, depth + 1));
	};

	switch (info.type) {
	case ShapeType::Box:
		info.halfExtents = ReadVec(Field(offset, "halfExtents"));
		break;

	case ShapeType::Sphere:
		break;

	case ShapeType::Capsule:
		info.vertexA = ReadVec(Field(offset, "vertexA"));
		info.vertexB = ReadVec(Field(offset, "vertexB"));
		break;

	case ShapeType::Cylinder:
		info.cylRadius = ReadReal(Field(offset, "cylRadius"));
		info.cylBaseRadiusFactor = ReadReal(Field(offset, "cylBaseRadiusFactorForHeightFieldCollisions"));
		info.vertexA = ReadVec(Field(offset, "vertexA"));
		info.vertexB = ReadVec(Field(offset, "vertexB"));
		info.perpendicular1 = ReadVec(Field(offset, "perpendicular1"));
		info.perpendicular2 = ReadVec(Field(offset, "perpendicular2"));
		break;

	case ShapeType::Triangle:
		// hkpTriangleShape: the three corners in vertexA/vertexB/translation's
		// slots would be confusing; expose them as a one-triangle mesh.
		info.planeEquations = {ReadVec(Field(offset, "vertexA")), ReadVec(Field(offset, "vertexB")),
		                       ReadVec(Field(offset, "vertexC"))};
		info.triangles.push_back({0, 1, 2});
		info.numVertices = 3;
		info.numTriangles = 1;
		break;

	case ShapeType::ConvexVertices: {
		if (ReadPtr(Field(offset, "connectivity")) != kNull) info.notKept.push_back("convex connectivity");
		info.aabbHalfExtents = ReadVec(Field(offset, "aabbHalfExtents"));
		info.aabbCenter = ReadVec(Field(offset, "aabbCenter"));
		info.halfExtents = info.aabbHalfExtents;
		info.aabbMin = {info.aabbCenter.x - info.aabbHalfExtents.x, info.aabbCenter.y - info.aabbHalfExtents.y,
		                info.aabbCenter.z - info.aabbHalfExtents.z, 0};
		info.aabbMax = {info.aabbCenter.x + info.aabbHalfExtents.x, info.aabbCenter.y + info.aabbHalfExtents.y,
		                info.aabbCenter.z + info.aabbHalfExtents.z, 0};
		info.numVertices = static_cast<int32_t>(ReadInt(Field(offset, "numVertices")));

		// rotatedVertices: hkpConvexVerticesShape::FourVectors {x, y, z} (48 bytes)
		ArrayRef rv = ReadArray(Field(offset, "rotatedVertices"));
		for (uint32_t i = 0; i < rv.count && rv.stride >= 48; i++) {
			const uint8_t* p = m_DataSection + rv.data + i * rv.stride;
			info.rotatedVertices.push_back({ReadVector4(p), ReadVector4(p + 16), ReadVector4(p + 32)});
		}
		ArrayRef pe = ReadArray(Field(offset, "planeEquations"));
		for (uint32_t i = 0; i < pe.count && pe.stride == 16; i++) {
			info.planeEquations.push_back(ReadVector4(m_DataSection + pe.data + i * 16));
		}
		break;
	}

	case ShapeType::ConvexTransform:
		// childShape is an embedded hkpSingleShapeContainer {vtable, childShape*}
		readChild("childShape.childShape");
		info.childTransform = ReadTransformField(Field(offset, "transform"));
		break;

	case ShapeType::ConvexTranslate:
		readChild("childShape.childShape");
		info.translation = ReadVec(Field(offset, "translation"));
		break;

	case ShapeType::Transform:
		readChild("childShape.childShape");
		info.childTransform = ReadTransformField(Field(offset, "transform"));
		break;

	case ShapeType::Mopp: {
		uint32_t code = ReadPtr(Field(offset, "code"));
		info.moppCodeOffset = code == kNull ? 0 : code;
		if (code != kNull && ClassAt(code)) {
			auto mc = std::make_shared<ShapeInfo::MoppCode>();
			mc->offset = ReadVec(Field(code, "info.offset"));
			mc->data = ReadU8Array(Field(code, "data"));
			mc->buildType = static_cast<int8_t>(ReadInt(Field(code, "buildType"), 2));
			info.moppCode = std::move(mc);
		}
		readChild("child.childShape");
		break;
	}

	case ShapeType::List: {
		info.listFlags = static_cast<uint16_t>(ReadInt(Field(offset, "flags")));
		info.numDisabledChildren = static_cast<uint16_t>(ReadInt(Field(offset, "numDisabledChildren")));
		info.listAabbHalfExtents = ReadVec(Field(offset, "aabbHalfExtents"));
		info.listAabbCenter = ReadVec(Field(offset, "aabbCenter"));
		ArrayRef ci = ReadArray(Field(offset, "childInfo"));
		for (uint32_t i = 0; i < ci.count && ci.elementClass; i++) {
			uint32_t e = ci.data + i * ci.stride;
			uint32_t child = ReadPtr(FieldOf(ci.elementClass, e, "shape"));
			if (child != kNull) info.children.push_back(ReadShape(child, depth + 1));
			info.childCollisionFilterInfos.push_back(
				static_cast<uint32_t>(ReadInt(FieldOf(ci.elementClass, e, "collisionFilterInfo"))));
		}
		break;
	}

	case ShapeType::SimpleContainer: { // hkpSimpleMeshShape
		info.meshRadius = ReadReal(Field(offset, "radius"));
		info.weldingType = static_cast<uint8_t>(ReadInt(Field(offset, "weldingType")));
		ArrayRef v = ReadArray(Field(offset, "vertices"));
		info.numVertices = static_cast<int32_t>(v.count);
		for (uint32_t i = 0; i < v.count && v.stride == 16; i++) {
			info.planeEquations.push_back(ReadVector4(m_DataSection + v.data + i * 16)); // vertex storage
		}
		ArrayRef t = ReadArray(Field(offset, "triangles"));
		bool welding = false;
		info.numTriangles = static_cast<int32_t>(t.count);
		for (uint32_t i = 0; i < t.count && t.elementClass; i++) {
			uint32_t e = t.data + i * t.stride;
			info.triangles.push_back({static_cast<uint32_t>(ReadInt(FieldOf(t.elementClass, e, "a"))),
			                          static_cast<uint32_t>(ReadInt(FieldOf(t.elementClass, e, "b"))),
			                          static_cast<uint32_t>(ReadInt(FieldOf(t.elementClass, e, "c")))});
			welding = welding || ReadInt(FieldOf(t.elementClass, e, "weldingInfo")) != 0;
		}
		if (welding) info.notKept.push_back("welding info");
		break;
	}

	case ShapeType::ExtendedMesh:
		ReadExtendedMeshShape(info, offset);
		break;

	case ShapeType::CompressedMesh:
		ReadCompressedMeshShape(info, offset);
		break;

	case ShapeType::BvTree:
	default:
		break;
	}

	return info;
}

// hkpStorageExtendedMeshShape: each triangles subpart i takes its vertices and
// indices from meshstorage[i]. The subpart's stridingType says which index
// array is used (INDICES_INT8 / INT16 / INT32) and indexStriding is the byte
// distance between triangles, so 16-bit triangles are 3 indices apart and
// 32-bit ones 4 (a, b, c and a word that is 0) in LU's files: all 6,570,532
// triangles of the 14,865 meshes with 32-bit indices are like that.
void HkxFile::ReadExtendedMeshShape(ShapeInfo& info, uint32_t offset) {
	ArrayRef storage = ReadArray(Field(offset, "meshstorage"));
	if (storage.count > 1) info.notKept.push_back("several triangle subparts");
	const auto welding = ReadU16Array(Field(offset, "weldingInfo"));
	if (std::any_of(welding.begin(), welding.end(), [](uint16_t w) { return w != 0; })) info.notKept.push_back("welding info");
	ArrayRef subparts = ReadArray(Field(offset, "trianglesSubparts"));
	const HkClass* subClass = subparts.elementClass;
	if (subparts.count && !subClass) subparts.count = 0;
	// From 6.5, a single subpart is kept in embeddedTrianglesSubpart and
	// trianglesSubparts points at it.
	if (!subparts.count) {
		if (auto emb = Field(offset, "embeddedTrianglesSubpart"); emb && storage.count == 1) {
			subClass = m_Registry->MemberClass(*emb.member);
			subparts = {emb.at, 1, subClass ? subClass->size : 0u, subClass};
		}
	}

	for (uint32_t s = 0; s < storage.count; s++) {
		uint32_t st = ResolvePointer(storage.data + s * 4);
		if (st == kNull || !ClassAt(st)) continue;

		uint32_t vertexBase = static_cast<uint32_t>(info.planeEquations.size());
		ArrayRef verts = ReadArray(Field(st, "vertices"));
		for (uint32_t i = 0; i < verts.count && verts.stride == 16; i++) {
			info.planeEquations.push_back(ReadVector4(m_DataSection + verts.data + i * 16));
		}

		int64_t numTris = -1, indexStriding = 0;
		std::string_view stridingType; // IndexStridingType item name; the values differ by version
		if (s < subparts.count && subClass) {
			uint32_t e = subparts.data + s * subparts.stride;
			numTris = ReadInt(FieldOf(subClass, e, "numTriangleShapes"), -1);
			indexStriding = ReadInt(FieldOf(subClass, e, "indexStriding"));
			if (auto f = FieldOf(subClass, e, "stridingType"); f && f.member->enum_def) {
				const char* n = f.member->enum_def->NameOf(static_cast<int32_t>(ReadInt(f)));
				if (n) stridingType = n;
			}
		}

		struct Src { const char* name; uint32_t width; std::string_view type; };
		const Src sources[] = {{"indices16", 2, "INDICES_INT16"}, {"indices32", 4, "INDICES_INT32"},
		                       {"indices8", 1, "INDICES_INT8"}};
		for (const auto& src : sources) {
			if (!stridingType.empty() && stridingType != src.type) continue;
			ArrayRef idx = ReadArray(Field(st, src.name));
			if (!idx.count || idx.stride != src.width) continue;
			uint32_t step = indexStriding > 0 ? static_cast<uint32_t>(indexStriding) / src.width
			                                  : (src.width == 4 ? 4u : 3u);
			if (step < 3) step = 3;
			uint32_t n = idx.count / step;
			if (numTris >= 0) n = std::min<uint32_t>(n, static_cast<uint32_t>(numTris));
			auto at = [&](uint32_t k) -> uint32_t {
				const uint8_t* p = m_DataSection + idx.data + k * src.width;
				return src.width == 4 ? ReadU32(p) : src.width == 2 ? ReadU16(p) : p[0];
			};
			for (uint32_t t = 0; t < n; t++) {
				info.triangles.push_back(
					{at(t * step) + vertexBase, at(t * step + 1) + vertexBase, at(t * step + 2) + vertexBase});
			}
			break;
		}
	}

	info.numVertices = static_cast<int32_t>(info.planeEquations.size());
	info.numTriangles = static_cast<int32_t>(info.triangles.size());
	info.meshRadius = ReadReal(Field(offset, "triangleRadius"));
	// Shape subparts: convex child shapes. Every version lists them in
	// shapesSubparts[i].childShapes; 6.5 also keeps them in
	// shapestorage[i].shapes (the member is gone from 7.0), so that is only
	// read when there are no shape subparts. LU's subparts all carry the
	// identity rotation and a zero translation, so the children are used as is.
	auto readChildren = [&](const ArrayRef& a) {
		for (uint32_t c = 0; c < a.count && a.stride == 4; c++) {
			uint32_t child = ResolvePointer(a.data + c * 4);
			if (child != kNull) info.children.push_back(ReadShape(child, 1));
		}
	};
	ArrayRef shapeSubparts = ReadArray(Field(offset, "shapesSubparts"));
	for (uint32_t s = 0; s < shapeSubparts.count && shapeSubparts.elementClass; s++) {
		uint32_t e = shapeSubparts.data + s * shapeSubparts.stride;
		readChildren(ReadArray(FieldOf(shapeSubparts.elementClass, e, "childShapes")));
	}
	if (!shapeSubparts.count) {
		ArrayRef shapes = ReadArray(Field(offset, "shapestorage"));
		for (uint32_t s = 0; s < shapes.count; s++) {
			uint32_t st = ResolvePointer(shapes.data + s * 4);
			if (st != kNull) readChildren(ReadArray(Field(st, "shapes")));
		}
	}
	// Downstream renderers treat a filled vertex/triangle list as a mesh.
	if (!info.planeEquations.empty()) info.type = ShapeType::SimpleContainer;
}

// hkpCompressedMeshShape (Havok 7.0 / 7.1 only; no LU file uses it).
// Vertex dequantization: world = chunk.offset + float3(quantized_u16) * error.
void HkxFile::ReadCompressedMeshShape(ShapeInfo& info, uint32_t offset) {
	auto cms = std::make_shared<ShapeInfo::CompressedMeshData>();
	cms->bitsPerIndex = static_cast<int32_t>(ReadInt(Field(offset, "bitsPerIndex")));
	cms->bitsPerWIndex = static_cast<int32_t>(ReadInt(Field(offset, "bitsPerWIndex")));
	cms->wIndexMask = static_cast<int32_t>(ReadInt(Field(offset, "wIndexMask")));
	cms->indexMask = static_cast<int32_t>(ReadInt(Field(offset, "indexMask")));
	cms->error = ReadReal(Field(offset, "error"));
	info.radius = ReadReal(Field(offset, "radius"));
	info.weldingType = static_cast<uint8_t>(ReadInt(Field(offset, "weldingType")));

	ArrayRef tf = ReadArray(Field(offset, "transforms"));
	for (uint32_t i = 0; i < tf.count && tf.stride == 64; i++) {
		cms->transforms.push_back(ReadTransform(m_DataSection + tf.data + i * 64));
	}
	ArrayRef bv = ReadArray(Field(offset, "bigVertices"));
	for (uint32_t i = 0; i < bv.count && bv.stride == 16; i++) {
		cms->bigVertices.push_back(ReadVector4(m_DataSection + bv.data + i * 16));
	}
	ArrayRef bt = ReadArray(Field(offset, "bigTriangles"));
	for (uint32_t i = 0; i < bt.count && bt.elementClass; i++) {
		uint32_t e = bt.data + i * bt.stride;
		ShapeInfo::CompressedMeshBigTriangle t;
		t.a = static_cast<uint16_t>(ReadInt(FieldOf(bt.elementClass, e, "a")));
		t.b = static_cast<uint16_t>(ReadInt(FieldOf(bt.elementClass, e, "b")));
		t.c = static_cast<uint16_t>(ReadInt(FieldOf(bt.elementClass, e, "c")));
		t.material = static_cast<uint32_t>(ReadInt(FieldOf(bt.elementClass, e, "material")));
		t.weldingInfo = static_cast<uint16_t>(ReadInt(FieldOf(bt.elementClass, e, "weldingInfo")));
		cms->bigTriangles.push_back(t);
	}
	ArrayRef ch = ReadArray(Field(offset, "chunks"));
	for (uint32_t i = 0; i < ch.count && ch.elementClass; i++) {
		uint32_t e = ch.data + i * ch.stride;
		ShapeInfo::CompressedMeshChunk c;
		c.offset = ReadVec(FieldOf(ch.elementClass, e, "offset"));
		c.vertices = ReadU16Array(FieldOf(ch.elementClass, e, "vertices"));
		c.indices = ReadU16Array(FieldOf(ch.elementClass, e, "indices"));
		c.stripLengths = ReadU16Array(FieldOf(ch.elementClass, e, "stripLengths"));
		c.weldingInfo = ReadU16Array(FieldOf(ch.elementClass, e, "weldingInfo"));
		c.materialInfo = static_cast<uint32_t>(ReadInt(FieldOf(ch.elementClass, e, "materialInfo")));
		c.reference = static_cast<uint16_t>(ReadInt(FieldOf(ch.elementClass, e, "reference"), 0xFFFF));
		c.transformIndex = static_cast<uint16_t>(ReadInt(FieldOf(ch.elementClass, e, "transformIndex"), 0xFFFF));
		cms->chunks.push_back(std::move(c));
	}
	ArrayRef cp = ReadArray(Field(offset, "convexPieces"));
	for (uint32_t i = 0; i < cp.count && cp.elementClass; i++) {
		uint32_t e = cp.data + i * cp.stride;
		ShapeInfo::CompressedMeshConvexPiece p;
		p.offset = ReadVec(FieldOf(cp.elementClass, e, "offset"));
		p.vertices = ReadU16Array(FieldOf(cp.elementClass, e, "vertices"));
		p.faceVertices = ReadU8Array(FieldOf(cp.elementClass, e, "faceVertices"));
		p.faceOffsets = ReadU16Array(FieldOf(cp.elementClass, e, "faceOffsets"));
		p.reference = static_cast<uint16_t>(ReadInt(FieldOf(cp.elementClass, e, "reference"), 0xFFFF));
		p.transformIndex = static_cast<uint16_t>(ReadInt(FieldOf(cp.elementClass, e, "transformIndex"), 0xFFFF));
		cms->convexPieces.push_back(std::move(p));
	}
	info.compressedMesh = cms;

	// Flatten into planeEquations (vertices) + triangles for mesh consumers.
	for (const auto& v : cms->bigVertices) info.planeEquations.push_back(v);
	for (const auto& t : cms->bigTriangles) {
		if (t.a < cms->bigVertices.size() && t.b < cms->bigVertices.size() && t.c < cms->bigVertices.size()) {
			info.triangles.push_back({t.a, t.b, t.c});
		}
	}
	for (const auto& chunk : cms->chunks) {
		uint32_t base = static_cast<uint32_t>(info.planeEquations.size());
		uint32_t numVerts = static_cast<uint32_t>(chunk.vertices.size()) / 3;
		for (uint32_t v = 0; v < numVerts; v++) {
			Vector4 p{chunk.offset.x + chunk.vertices[v * 3] * cms->error,
			          chunk.offset.y + chunk.vertices[v * 3 + 1] * cms->error,
			          chunk.offset.z + chunk.vertices[v * 3 + 2] * cms->error, 0.0f};
			if (chunk.transformIndex != 0xFFFF && chunk.transformIndex < cms->transforms.size()) {
				const auto& t = cms->transforms[chunk.transformIndex];
				p = {t.col0.x * p.x + t.col1.x * p.y + t.col2.x * p.z + t.translation.x,
				     t.col0.y * p.x + t.col1.y * p.y + t.col2.y * p.z + t.translation.y,
				     t.col0.z * p.x + t.col1.z * p.y + t.col2.z * p.z + t.translation.z, 0.0f};
			}
			info.planeEquations.push_back(p);
		}
		auto add = [&](uint32_t a, uint32_t b, uint32_t c) {
			if (a < numVerts && b < numVerts && c < numVerts) info.triangles.push_back({base + a, base + b, base + c});
		};
		if (chunk.stripLengths.empty()) {
			for (size_t j = 0; j + 2 < chunk.indices.size(); j += 3) add(chunk.indices[j], chunk.indices[j + 1], chunk.indices[j + 2]);
		} else {
			size_t pos = 0;
			for (uint16_t len : chunk.stripLengths) {
				if (pos + len > chunk.indices.size()) break;
				for (uint16_t s = 0; s + 2 < len; s++) {
					uint32_t a = chunk.indices[pos + s], b = chunk.indices[pos + s + 1], c = chunk.indices[pos + s + 2];
					if (a == b || b == c || a == c) continue;
					if (s % 2 == 0) add(a, b, c); else add(b, a, c);
				}
				pos += len;
			}
		}
	}
	info.numVertices = static_cast<int32_t>(info.planeEquations.size());
	info.numTriangles = static_cast<int32_t>(info.triangles.size());
	if (!info.planeEquations.empty()) info.type = ShapeType::SimpleContainer;
}

// ---------------------------------------------------------------------------
// Rigid bodies and physics systems
// ---------------------------------------------------------------------------

RigidBodyInfo HkxFile::ReadRigidBody(uint32_t offset) {
	RigidBodyInfo rb;
	rb.dataOffset = offset;
	if (offset >= m_DataSectionSize || !ClassAt(offset)) return rb;
	auto F = [&](std::string_view path) { return Field(offset, path); };

	uint32_t shapeOff = ReadPtr(F("collidable.shape"));
	if (shapeOff != kNull) {
		auto classIt = m_ObjectClasses.find(shapeOff);
		if (classIt != m_ObjectClasses.end() && ClassifyShape(classIt->second) != ShapeType::Unknown) {
			rb.shapeOffset = shapeOff;
			rb.shape = ReadShape(shapeOff);
		}
	}
	rb.shapeKey = static_cast<uint32_t>(ReadInt(F("collidable.shapeKey"), 0xFFFFFFFF));
	rb.userData = static_cast<uint32_t>(ReadInt(F("userData")));
	rb.collisionFilterInfo = static_cast<uint32_t>(ReadInt(F("collidable.broadPhaseHandle.collisionFilterInfo")));
	rb.qualityType = static_cast<int8_t>(ReadInt(F("collidable.broadPhaseHandle.objectQualityType")));
	rb.allowedPenetrationDepth = ReadReal(F("collidable.allowedPenetrationDepth"));

	rb.material.responseType = static_cast<int8_t>(ReadInt(F("material.responseType")));
	rb.material.friction = ReadReal(F("material.friction"), rb.material.friction);
	rb.material.restitution = ReadReal(F("material.restitution"), rb.material.restitution);
	rb.friction = rb.material.friction;
	rb.restitution = rb.material.restitution;

	rb.damageMultiplier = ReadReal(F("damageMultiplier"), rb.damageMultiplier);
	// 7.1 renamed processContactCallbackDelay to contactPointCallbackDelay.
	if (auto f = F("contactPointCallbackDelay")) rb.contactPointCallbackDelay = static_cast<uint16_t>(ReadInt(f));
	else if (auto g = F("processContactCallbackDelay")) rb.contactPointCallbackDelay = static_cast<uint16_t>(ReadInt(g));
	rb.autoRemoveLevel = static_cast<int8_t>(ReadInt(F("autoRemoveLevel")));
	if (auto f = F("numShapeKeysInContactPointProperties")) rb.numShapeKeysInContactPointProperties = static_cast<uint8_t>(ReadInt(f));
	else if (auto g = F("numUserDatasInContactPointProperties")) rb.numShapeKeysInContactPointProperties = static_cast<uint8_t>(ReadInt(g));
	rb.responseModifierFlags = static_cast<uint8_t>(ReadInt(F("responseModifierFlags")));
	rb.uid = static_cast<uint32_t>(ReadInt(F("uid"), 0xFFFFFFFF));

	auto& m = rb.motion;
	if (auto f = F("motion.type")) {
		const char* n = f.member->enum_def ? f.member->enum_def->NameOf(static_cast<int32_t>(ReadInt(f))) : nullptr;
		m.type = MotionTypeFromItemName(n ? n : "");
	}
	m.deactivationIntegrateCounter = static_cast<uint8_t>(ReadInt(F("motion.deactivationIntegrateCounter")));
	if (auto f = F("motion.deactivationNumInactiveFrames"); Fits(f)) {
		m.deactivationNumInactiveFrames[0] = ReadU16(m_DataSection + f.at);
		if (f.member->size >= 4) m.deactivationNumInactiveFrames[1] = ReadU16(m_DataSection + f.at + 2);
	}

	auto& ms = m.motionState;
	ms.transform = ReadTransformField(F("motion.motionState.transform"));
	ms.centerOfMass0 = ReadVec(F("motion.motionState.sweptTransform.centerOfMass0"));
	ms.centerOfMass1 = ReadVec(F("motion.motionState.sweptTransform.centerOfMass1"));
	ms.rotation0 = ReadQuatField(F("motion.motionState.sweptTransform.rotation0"));
	ms.rotation1 = ReadQuatField(F("motion.motionState.sweptTransform.rotation1"));
	ms.centerOfMassLocal = ReadVec(F("motion.motionState.sweptTransform.centerOfMassLocal"));
	ms.deltaAngle = ReadVec(F("motion.motionState.deltaAngle"));
	ms.objectRadius = ReadReal(F("motion.motionState.objectRadius"));
	ms.linearDamping = ReadReal(F("motion.motionState.linearDamping"));
	ms.angularDamping = ReadReal(F("motion.motionState.angularDamping"));
	// A float in 4.5; from 5.1 an hkUFloat8 (a uint8 index into the client's
	// table), decoded here to the same units.
	auto velocity = [&](std::string_view path) {
		auto f = F(path);
		if (f && f.member->type == HkType::UInt8) {
			return lu::assets::havok::HkUFloat8ToReal(static_cast<uint8_t>(ReadInt(f)));
		}
		return ReadReal(f);
	};
	ms.maxLinearVelocity = velocity("motion.motionState.maxLinearVelocity");
	ms.maxAngularVelocity = velocity("motion.motionState.maxAngularVelocity");
	ms.deactivationClass = static_cast<uint8_t>(ReadInt(F("motion.motionState.deactivationClass")));
	rb.position = ms.transform.translation;
	rb.rotation = ms.rotation1;

	m.inertiaAndMassInv = ReadVec(F("motion.inertiaAndMassInv"));
	rb.hasSavedMotion = ReadPtr(F("motion.savedMotion")) != kNull;
	m.linearVelocity = ReadVec(F("motion.linearVelocity"));
	m.angularVelocity = ReadVec(F("motion.angularVelocity"));
	m.deactivationRefPosition[0] = ReadVec(F("motion.deactivationRefPosition"), 0);
	m.deactivationRefPosition[1] = ReadVec(F("motion.deactivationRefPosition"), 1);
	if (m.inertiaAndMassInv.w != 0.0f) rb.mass = 1.0f / m.inertiaAndMassInv.w;
	m.gravityFactor = ReadReal(F("motion.gravityFactor"), 1.0f); // 6.5+

	rb.name = ReadStr(F("name"));
	return rb;
}

PhysicsSystemInfo HkxFile::ReadPhysicsSystem(uint32_t offset) {
	PhysicsSystemInfo sys;
	if (offset >= m_DataSectionSize || !ClassAt(offset)) return sys;

	auto pointers = [&](std::string_view path, std::vector<uint32_t>& out) {
		ArrayRef a = ReadArray(Field(offset, path));
		for (uint32_t i = 0; i < a.count && a.stride == 4; i++) {
			uint32_t p = ResolvePointer(a.data + i * 4);
			if (p != kNull) out.push_back(p);
		}
	};
	pointers("rigidBodies", sys.rigidBodyOffsets);
	for (uint32_t rb : sys.rigidBodyOffsets) sys.rigidBodies.push_back(ReadRigidBody(rb));
	pointers("constraints", sys.constraintOffsets);
	pointers("actions", sys.actionOffsets);
	pointers("phantoms", sys.phantomOffsets);
	sys.name = ReadStr(Field(offset, "name"));
	sys.userData = static_cast<uint32_t>(ReadInt(Field(offset, "userData")));
	sys.active = ReadInt(Field(offset, "active"), 1) != 0;
	return sys;
}

PhysicsDataInfo HkxFile::ReadPhysicsData(uint32_t offset) {
	PhysicsDataInfo data;
	if (offset >= m_DataSectionSize || !ClassAt(offset)) return data;
	data.worldCinfoOffset = ReadPtr(Field(offset, "worldCinfo"));
	ArrayRef a = ReadArray(Field(offset, "systems"));
	for (uint32_t i = 0; i < a.count && a.stride == 4; i++) {
		uint32_t s = ResolvePointer(a.data + i * 4);
		if (s == kNull) continue;
		data.systemOffsets.push_back(s);
		data.systems.push_back(ReadPhysicsSystem(s));
	}
	return data;
}

// hkRootLevelContainer::namedVariants: until 6.5 a SimpleArray of
// {name, className, hkVariant{object, class}} (16 bytes); from 7.0 an hkArray of
// {name, className, object*} (12 bytes).
RootLevelContainerInfo HkxFile::ReadRootLevelContainer(uint32_t offset) {
	RootLevelContainerInfo rlc;
	if (offset >= m_DataSectionSize || !ClassAt(offset)) return rlc;
	ArrayRef a = ReadArray(Field(offset, "namedVariants"));
	for (uint32_t i = 0; i < a.count && a.elementClass; i++) {
		uint32_t e = a.data + i * a.stride;
		NamedVariant nv;
		nv.name = ReadStr(FieldOf(a.elementClass, e, "name"));
		nv.className = ReadStr(FieldOf(a.elementClass, e, "className"));
		nv.objectOffset = ReadPtr(FieldOf(a.elementClass, e, "variant")); // object pointer comes first in hkVariant
		rlc.namedVariants.push_back(nv);
	}
	return rlc;
}

// ---------------------------------------------------------------------------
// hkxScene
// ---------------------------------------------------------------------------

// Vertex positions (and normals) of an hkxVertexBuffer, by version:
//   4.5 / 5.1: vertexData is a homogeneous array of a vertex struct; `format`
//              (hkxVertexFormat) gives its stride and position/normal offsets.
//   6.5:       vertexData as above; `vertexDesc` (hkxVertexDescription) gives
//              the stride and per-usage byte offsets.
//   7.0 / 7.1: `data` (hkxVertexBufferVertexData) keeps each component kind in
//              its own array; `desc.decls` gives each usage's byteOffset and
//              byteStride within the array for its data type.
SceneMesh HkxFile::ReadSceneMesh(uint32_t meshSectionOffset) {
	SceneMesh mesh;
	if (!ClassAt(meshSectionOffset)) return mesh;
	uint32_t vb = ReadPtr(Field(meshSectionOffset, "vertexBuffer"));
	if (vb == kNull || !ClassAt(vb)) return mesh;

	auto readVerts = [&](uint32_t base, uint32_t count, uint32_t stride, int64_t posOff, int64_t nrmOff, uint32_t limit) {
		if (!stride || posOff < 0) return;
		for (uint32_t v = 0; v < count; v++) {
			uint64_t p = static_cast<uint64_t>(base) + static_cast<uint64_t>(v) * stride + posOff;
			if (p + 16 > limit) break;
			mesh.vertices.push_back(ReadVector4(m_DataSection + p));
		}
		if (nrmOff < 0) return;
		for (uint32_t v = 0; v < count; v++) {
			uint64_t p = static_cast<uint64_t>(base) + static_cast<uint64_t>(v) * stride + nrmOff;
			if (p + 16 > limit) break;
			mesh.normals.push_back(ReadVector4(m_DataSection + p));
		}
	};
	const uint32_t limit = static_cast<uint32_t>(m_DataSectionSize);

	if (auto data = Field(vb, "data")) {
		// 7.0 / 7.1
		const HkClass* dataClass = m_Registry->MemberClass(*data.member);
		ArrayRef vec = ReadArray(FieldOf(dataClass, data.at, "vectorData"));
		ArrayRef flt = ReadArray(FieldOf(dataClass, data.at, "floatData"));
		uint32_t numVerts = static_cast<uint32_t>(ReadInt(FieldOf(dataClass, data.at, "numVerts")));
		auto desc = Field(vb, "desc");
		const HkClass* descClass = desc ? m_Registry->MemberClass(*desc.member) : nullptr;
		ArrayRef decls = ReadArray(FieldOf(descClass, desc.at, "decls"));
		int64_t posOff = -1, nrmOff = -1;
		uint32_t posStride = 0, nrmStride = 0;
		bool posInVec = true, nrmInVec = true;
		for (uint32_t i = 0; i < decls.count && decls.elementClass; i++) {
			uint32_t e = decls.data + i * decls.stride;
			int64_t usage = ReadInt(FieldOf(decls.elementClass, e, "usage"));
			int64_t type = ReadInt(FieldOf(decls.elementClass, e, "type"));
			int64_t off = ReadInt(FieldOf(decls.elementClass, e, "byteOffset"));
			uint32_t stride = static_cast<uint32_t>(ReadInt(FieldOf(decls.elementClass, e, "byteStride")));
			bool inVec = type == 6 || type == 7; // HKX_DT_FLOAT3 / FLOAT4 live in vectorData
			if (usage == 1 && posOff < 0) { posOff = off; posStride = stride; posInVec = inVec; }
			if (usage == 4 && nrmOff < 0) { nrmOff = off; nrmStride = stride; nrmInVec = inVec; }
		}
		uint32_t vecStride = static_cast<uint32_t>(ReadInt(FieldOf(dataClass, data.at, "vectorStride")));
		if (posOff < 0) { posOff = 0; posStride = vecStride ? vecStride : 16; } // no declarations: first vector
		if (!posStride) posStride = vecStride ? vecStride : 16;
		if (!nrmStride) nrmStride = vecStride ? vecStride : 16;
		if (!numVerts) return mesh;
		const ArrayRef& ps = posInVec ? vec : flt;
		if (ps.count) {
			uint32_t end = ps.data + ps.count * ps.stride;
			readVerts(ps.data, numVerts, posStride, posOff, -1, end);
			if (nrmOff >= 0) {
				const ArrayRef& ns = nrmInVec ? vec : flt;
				uint32_t nend = ns.data + ns.count * ns.stride;
				for (uint32_t v = 0; v < numVerts && ns.count; v++) {
					uint64_t p = static_cast<uint64_t>(ns.data) + static_cast<uint64_t>(v) * nrmStride + nrmOff;
					if (p + 16 > nend) break;
					mesh.normals.push_back(ReadVector4(m_DataSection + p));
				}
			}
		}
	} else if (auto vd = Field(vb, "vertexData")) {
		ArrayRef arr = ReadArray(vd);
		uint32_t stride = 0;
		int64_t posOff = -1, nrmOff = -1;
		if (auto fmt = Field(vb, "format")) {
			// 4.5 / 5.1: hkxVertexFormat (byte offsets, 0xFF = absent... normal 0 is valid)
			uint32_t f = ReadPtr(fmt);
			if (f != kNull && ClassAt(f)) {
				stride = static_cast<uint32_t>(ReadInt(Field(f, "stride")));
				posOff = ReadInt(Field(f, "positionOffset"), -1);
				int64_t n = ReadInt(Field(f, "normalOffset"), -1);
				if (n != 0xFF && n != posOff) nrmOff = n;
			}
		} else if (auto desc = Field(vb, "vertexDesc")) {
			// 6.5: hkxVertexDescription {stride, decls[]}
			uint32_t d = ReadPtr(desc);
			if (d != kNull && ClassAt(d)) {
				stride = static_cast<uint32_t>(ReadInt(Field(d, "stride")));
				ArrayRef decls = ReadArray(Field(d, "decls"));
				for (uint32_t i = 0; i < decls.count && decls.elementClass; i++) {
					uint32_t e = decls.data + i * decls.stride;
					int64_t usage = ReadInt(FieldOf(decls.elementClass, e, "usage"));
					int64_t off = ReadInt(FieldOf(decls.elementClass, e, "byteOffset"));
					if (usage == 1 && posOff < 0) posOff = off;
					if (usage == 4 && nrmOff < 0) nrmOff = off;
				}
			}
		}
		if (arr.data != kNull && stride) {
			uint64_t end = static_cast<uint64_t>(arr.data) + static_cast<uint64_t>(arr.count) * stride;
			readVerts(arr.data, arr.count, stride, posOff, nrmOff, static_cast<uint32_t>(std::min<uint64_t>(end, limit)));
		}
	}
	if (mesh.vertices.empty()) return mesh;

	ArrayRef ibs = ReadArray(Field(meshSectionOffset, "indexBuffers"));
	for (uint32_t b = 0; b < ibs.count && ibs.stride == 4; b++) {
		uint32_t ib = ResolvePointer(ibs.data + b * 4);
		if (ib == kNull || !ClassAt(ib)) continue;
		int64_t indexType = ReadInt(Field(ib, "indexType"));
		uint32_t vertexBase = static_cast<uint32_t>(ReadInt(Field(ib, "vertexBaseOffset")));
		std::vector<uint32_t> indices;
		ArrayRef i16 = ReadArray(Field(ib, "indices16"));
		ArrayRef i32 = ReadArray(Field(ib, "indices32"));
		if (i16.count && i16.stride == 2) {
			for (uint32_t j = 0; j < i16.count; j++) indices.push_back(ReadU16(m_DataSection + i16.data + j * 2));
		} else if (i32.count && i32.stride == 4) {
			for (uint32_t j = 0; j < i32.count; j++) indices.push_back(ReadU32(m_DataSection + i32.data + j * 4));
		} else {
			// No index array: `length` consecutive vertices from vertexBaseOffset.
			uint32_t len = static_cast<uint32_t>(ReadInt(Field(ib, "length")));
			for (uint32_t j = 0; j < len; j++) indices.push_back(vertexBase + j);
		}
		// hkxIndexBuffer::IndexType: 1 = INDEX_TYPE_TRI_LIST, 2 = INDEX_TYPE_TRI_STRIP
		if (indexType == 1) {
			for (size_t j = 0; j + 2 < indices.size(); j += 3) mesh.triangles.push_back({indices[j], indices[j + 1], indices[j + 2]});
		} else if (indexType == 2) {
			for (size_t j = 0; j + 2 < indices.size(); j++) {
				uint32_t a = indices[j], b2 = indices[j + 1], c = indices[j + 2];
				if (a == b2 || b2 == c || a == c) continue;
				if (j % 2 == 0) mesh.triangles.push_back({a, b2, c}); else mesh.triangles.push_back({b2, a, c});
			}
		}
	}
	return mesh;
}

SceneNode HkxFile::ReadSceneNode(uint32_t nodeOffset, SceneInfo& scene, int depth) {
	SceneNode node;
	if (!ClassAt(nodeOffset) || depth > 256) return node;
	node.name = ReadStr(Field(nodeOffset, "name"));

	// keyFrames: the first matrix is the node's local transform.
	ArrayRef kf = ReadArray(Field(nodeOffset, "keyFrames"));
	if (kf.count && kf.stride == 64) node.transform = ReadTransform(m_DataSection + kf.data);

	// object: a pointer from 7.0, an hkVariant {object, class} before.
	uint32_t obj = ReadPtr(Field(nodeOffset, "object"));
	if (obj != kNull) {
		auto it = m_ObjectClasses.find(obj);
		if (it != m_ObjectClasses.end() && it->second == "hkxMesh") {
			ArrayRef secs = ReadArray(Field(obj, "sections"));
			for (uint32_t s = 0; s < secs.count && secs.stride == 4; s++) {
				uint32_t sec = ResolvePointer(secs.data + s * 4);
				if (sec == kNull) continue;
				SceneMesh mesh = ReadSceneMesh(sec);
				if (!mesh.vertices.empty()) {
					node.meshIndex = static_cast<int>(scene.meshes.size());
					scene.meshes.push_back(std::move(mesh));
				}
			}
		}
	}

	ArrayRef ch = ReadArray(Field(nodeOffset, "children"));
	for (uint32_t c = 0; c < ch.count && ch.stride == 4; c++) {
		uint32_t child = ResolvePointer(ch.data + c * 4);
		if (child == kNull) continue;
		int idx = static_cast<int>(scene.nodes.size());
		scene.nodes.push_back({});
		SceneNode n = ReadSceneNode(child, scene, depth + 1);
		scene.nodes[idx] = std::move(n);
		node.childIndices.push_back(idx);
	}
	return node;
}

SceneInfo HkxFile::ReadScene(uint32_t sceneOffset) {
	SceneInfo scene;
	if (!ClassAt(sceneOffset)) return scene;
	scene.modeller = ReadStr(Field(sceneOffset, "modeller"));
	uint32_t root = ReadPtr(Field(sceneOffset, "rootNode"));
	if (root != kNull) {
		scene.rootNodeIndex = static_cast<int>(scene.nodes.size());
		scene.nodes.push_back({});
		SceneNode n = ReadSceneNode(root, scene, 0);
		scene.nodes[scene.rootNodeIndex] = std::move(n);
	}
	return scene;
}

} // namespace Hkx
