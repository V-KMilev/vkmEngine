#define VKM_LOG_CATEGORY "IO"

#include "io/asset/cooked/asset_cook.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "io/asset/byte_stream.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine::AssetCook {

namespace {

constexpr char     MAGIC[4]        = {'V', 'K', 'M', 'C'};
constexpr uint32_t ENDIAN_SENTINEL = 0x01020304u;

// Written to a file as they are in memory, so a change of their layout changes the format.
static_assert(sizeof(Vertex) == 48, "Vertex layout changed - bump COOKER_VERSION");
static_assert(sizeof(SkinVertex) == 12, "SkinVertex layout changed - bump COOKER_VERSION");
static_assert(sizeof(BonePose) == 40, "BonePose layout changed - bump COOKER_VERSION");
static_assert(sizeof(ClipBone) == 24, "ClipBone layout changed - bump COOKER_VERSION");
static_assert(sizeof(FontGlyph) == 36, "FontGlyph layout changed - bump COOKER_VERSION");
static_assert(sizeof(KerningPair) == 8, "KerningPair layout changed - bump COOKER_VERSION");

// The names come after the table, one after another.
struct BoneRecord {
    int32_t  parent  = 0;
    uint32_t nameLen = 0;
};

// The names come after the table, one after another.
struct MarkerRecord {
    float    time    = 0.0f;
    uint32_t nameLen = 0;
};
static_assert(sizeof(BoneRecord) == 8 && sizeof(MarkerRecord) == 8, "a record is its two fields alone");

struct CookedHeader {
    uint32_t sentinel      = 0;
    uint16_t assetKind     = 0;
    uint16_t cookerVersion = 0;
    uint64_t payloadBytes  = 0;
};

// The kind and the version are not judged here, because isCookedCurrent logs nothing.
enum class HeaderRead { Ok, BadMagic, ForeignEndian, Truncated };

HeaderRead readHeaderFields(std::istream& is, CookedHeader& out) {
    ByteReader r(is, static_cast<uint64_t>(HEADER_BYTES));
    char magic[4] = {};
    if (!r.raw(magic) || std::memcmp(magic, MAGIC, 4) != 0) return HeaderRead::BadMagic;
    if (!r.raw(out.sentinel))                                return HeaderRead::Truncated;
    if (out.sentinel != ENDIAN_SENTINEL)                     return HeaderRead::ForeignEndian;
    if (!r.raw(out.assetKind) || !r.raw(out.cookerVersion)
        || !r.raw(out.payloadBytes)) return HeaderRead::Truncated;
    return HeaderRead::Ok;
}

// The stream is then at the start of the body.
bool readHeader(
    std::istream& is,
    const std::filesystem::path& path,
    uint16_t expectKind,
    uint64_t& outPayloadBytes
) {
    const std::string p = path.string();
    CookedHeader header;
    switch (readHeaderFields(is, header)) {
        case HeaderRead::Ok: break;
        case HeaderRead::BadMagic:
            LOG_ERROR("Cooked asset '%s': bad magic", p.c_str());
            return false;
        case HeaderRead::ForeignEndian:
            LOG_ERROR("Cooked asset '%s': endian/sentinel mismatch (0x%08x)", p.c_str(), header.sentinel);
            return false;
        case HeaderRead::Truncated:
            LOG_ERROR("Cooked asset '%s': truncated header", p.c_str());
            return false;
    }
    if (header.assetKind != expectKind) {
        LOG_ERROR(
            "Cooked asset '%s': wrong asset kind %u (expected %u)",
            p.c_str(),
            header.assetKind,
            expectKind
        );
        return false;
    }
    if (header.cookerVersion != COOKER_VERSION) {
        LOG_ERROR(
            "Cooked asset '%s': baked by cooker version %u, not %u",
            p.c_str(),
            header.cookerVersion,
            COOKER_VERSION
        );
        return false;
    }
    outPayloadBytes = header.payloadBytes;
    return true;
}

// Subtracted and not added, because a damaged payloadBytes would overflow the sum.
bool payloadFillsFile(std::istream& is, uint64_t payloadBytes, std::streamoff& outFileSize) {
    is.seekg(0, std::ios::end);
    outFileSize = is.tellg();
    return outFileSize >= HEADER_BYTES
        && payloadBytes == static_cast<uint64_t>(outFileSize - HEADER_BYTES);
}

// So that a damaged count cannot cause a huge allocation. The stream is then at the start of the body.
bool verifyFileSize(std::istream& is, const std::filesystem::path& path, uint64_t payloadBytes) {
    std::streamoff fileSize = 0;
    const bool fills = payloadFillsFile(is, payloadBytes, fileSize);
    is.seekg(HEADER_BYTES, std::ios::beg);
    if (!fills) {
        LOG_ERROR(
            "Cooked asset '%s': size mismatch (file %lld, header %lld + payload %llu)",
            path.string().c_str(),
            static_cast<long long>(fileSize),
            static_cast<long long>(HEADER_BYTES),
            static_cast<unsigned long long>(payloadBytes)
        );
        return false;
    }
    return true;
}

bool openCookedRead(
    std::ifstream& is,
    const std::filesystem::path& path,
    uint16_t expectKind,
    const char* what,
    uint64_t& payloadBytes
) {
    is.open(path, std::ios::binary);
    if (!is) {
        LOG_ERROR("Cooked %s '%s': cannot open", what, path.string().c_str());
        return false;
    }
    return readHeader(is, path, expectKind, payloadBytes) && verifyFileSize(is, path, payloadBytes);
}

bool writeCookedFile(
    const std::filesystem::path& path,
    uint16_t assetKind,
    const std::vector<uint8_t>& body,
    const char* what
) {
    std::vector<uint8_t> header;
    ByteWriter w(header);
    w.raw(MAGIC);
    w.raw(ENDIAN_SENTINEL);
    w.raw(assetKind);
    w.raw(COOKER_VERSION);
    w.raw(static_cast<uint64_t>(body.size()));

    WholeFileWrite cooked(path, std::ios::binary, what);
    if (!cooked) return false;
    std::ofstream& os = cooked.stream();
    os.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    os.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
    return cooked.commit();
}

bool isSound(const std::string& fault, const char* what, const std::filesystem::path& path) {
    if (fault.empty()) return true;
    LOG_ERROR("Cooked %s '%s' is unsound - %s", what, path.string().c_str(), fault.c_str());
    return false;
}

template<typename E>
bool namesEnumerator(E value) {
    using Byte = std::underlying_type_t<E>;
    return static_cast<Byte>(value) < static_cast<Byte>(E::Count);
}

bool namesEnumerators(const TextureParams& params) {
    return namesEnumerator(params.internalFormat) && namesEnumerator(params.wrapS)
        && namesEnumerator(params.wrapT) && namesEnumerator(params.filterOverride);
}

} // namespace

bool writeMesh(const std::filesystem::path& path, const MeshAsset& mesh) {
    if (!isSound(findMeshFault(mesh), "mesh", path)) return false;

    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(static_cast<uint64_t>(mesh.vertices.size()));
    w.raw(static_cast<uint64_t>(mesh.indices.size()));
    w.raw(static_cast<uint64_t>(mesh.skin.size()));
    w.raw(static_cast<uint64_t>(mesh.lightmapUVs.size()));
    w.raw(mesh.skinRadius);
    w.raw(mesh.drawnFrom);
    w.raw(static_cast<uint32_t>(mesh.skeleton.size()));
    w.raw(static_cast<uint32_t>(mesh.material.size()));
    w.raw(static_cast<uint32_t>(mesh.chartsOf.size()));
    w.raw(mesh.lightmapSide);
    w.bulk(mesh.vertices);
    w.bulk(mesh.indices);
    w.bulk(mesh.skin);
    w.bulk(mesh.lightmapUVs);
    w.chars(mesh.skeleton);
    w.chars(mesh.material);
    w.chars(mesh.chartsOf);
    return writeCookedFile(path, COOKED_KIND<MeshAsset>, body, "Cooked mesh");
}

bool isCookedCurrent(AssetType type, const std::filesystem::path& path) {
    const uint16_t expectKind = cookedKindOf(type);
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;

    // A cook of another version may have made the key, and a hash cannot show that a path was put together wrongly.
    CookedHeader header;
    if (readHeaderFields(is, header) != HeaderRead::Ok) return false;
    if (header.assetKind != expectKind || header.cookerVersion != COOKER_VERSION) return false;

    // Other programs can leave a file that is too short.
    std::streamoff fileSize = 0;
    return payloadFillsFile(is, header.payloadBytes, fileSize);
}

bool readMesh(const std::filesystem::path& path, MeshAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<MeshAsset>, "mesh", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    MeshAsset mesh;
    uint64_t vertexCount = 0;
    uint64_t indexCount  = 0;
    uint64_t skinCount   = 0;
    uint64_t uvCount     = 0;
    uint32_t skeletonNameLen = 0;
    uint32_t materialNameLen = 0;
    uint32_t chartsNameLen   = 0;
    if (!r.raw(vertexCount) || !r.raw(indexCount) || !r.raw(skinCount) || !r.raw(uvCount)
        || !r.raw(mesh.skinRadius) || !r.raw(mesh.drawnFrom)
        || !r.raw(skeletonNameLen) || !r.raw(materialNameLen)
        || !r.raw(chartsNameLen) || !r.raw(mesh.lightmapSide)
        || !r.bulk(mesh.vertices, vertexCount) || !r.bulk(mesh.indices, indexCount)
        || !r.bulk(mesh.skin, skinCount) || !r.bulk(mesh.lightmapUVs, uvCount)
        || !r.chars(mesh.skeleton, skeletonNameLen) || !r.chars(mesh.material, materialNameLen)
        || !r.chars(mesh.chartsOf, chartsNameLen) || r.left() != 0) {
        LOG_ERROR("Cooked mesh '%s': its counts and its length disagree", p.c_str());
        return false;
    }
    if (!isSound(findMeshFault(mesh), "mesh", path)) return false;

    out.skinRadius   = mesh.skinRadius;
    out.drawnFrom    = mesh.drawnFrom;
    out.lightmapSide = mesh.lightmapSide;
    out.vertices     = std::move(mesh.vertices);
    out.indices      = std::move(mesh.indices);
    out.skin         = std::move(mesh.skin);
    out.lightmapUVs  = std::move(mesh.lightmapUVs);
    out.skeleton     = std::move(mesh.skeleton);
    out.material     = std::move(mesh.material);
    out.chartsOf     = std::move(mesh.chartsOf);
    // The bounds are not stored.
    out.computeAndSetBounds();
    return true;
}

bool writeTexture(const std::filesystem::path& path, const TextureAsset& texture) {
    if (!isSound(findTextureFault(texture), "texture", path)) return false;

    const TextureParams& tp = texture.params;
    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(tp.width);
    w.raw(tp.height);
    w.raw(tp.internalFormat);
    w.raw(tp.wrapS);
    w.raw(tp.wrapT);
    w.raw(tp.filterOverride);
    w.raw(static_cast<uint8_t>(tp.generateMipmaps));
    w.raw(tp.mipLevels);
    w.raw(static_cast<uint64_t>(texture.pixelData.size()));
    w.bulk(texture.pixelData);
    return writeCookedFile(path, COOKED_KIND<TextureAsset>, body, "Cooked texture");
}

namespace {

enum class TexturePart { Whole, Params };

bool readTexturePart(const std::filesystem::path& path, TexturePart part, TextureAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<TextureAsset>, "texture", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    TextureAsset   texture;
    TextureParams& tp = texture.params;
    uint8_t generateMipmaps = 0;
    uint64_t pixelBytes = 0;
    if (!r.raw(tp.width) || !r.raw(tp.height)
        || !r.raw(tp.internalFormat)
        || !r.raw(tp.wrapS) || !r.raw(tp.wrapT) || !r.raw(tp.filterOverride)
        || !r.raw(generateMipmaps) || !r.raw(tp.mipLevels) || !r.raw(pixelBytes)
        || r.left() != pixelBytes
        || (part == TexturePart::Whole && !r.bulk(texture.pixelData, pixelBytes))) {
        LOG_ERROR("Cooked texture '%s': its counts and its length disagree", p.c_str());
        return false;
    }
    tp.generateMipmaps = (generateMipmaps != 0);

    if (!namesEnumerators(tp)) {
        LOG_ERROR("Cooked texture '%s': a format byte names no enumerator", p.c_str());
        return false;
    }

    if (!isSound(findTextureFault(tp, pixelBytes), "texture", path)) return false;

    out.params    = tp;
    out.pixelData = std::move(texture.pixelData);
    return true;
}

} // namespace

bool readTexture(const std::filesystem::path& path, TextureAsset& out) {
    return readTexturePart(path, TexturePart::Whole, out);
}

bool readTextureParams(const std::filesystem::path& path, TextureAsset& out) {
    return readTexturePart(path, TexturePart::Params, out);
}

bool writeSkeleton(const std::filesystem::path& path, const SkeletonAsset& skeleton) {
    // The writes below read one element per bone from each array.
    if (!isSound(findSkeletonFault(skeleton), "skeleton", path)) return false;

    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(static_cast<uint64_t>(skeleton.bones.size()));
    for (const Bone& bone : skeleton.bones) {
        w.raw(BoneRecord{bone.parent, static_cast<uint32_t>(bone.name.size())});
    }
    w.bulk(skeleton.inverseBind);
    w.bulk(skeleton.bindPose);
    for (const Bone& bone : skeleton.bones) w.chars(bone.name);
    return writeCookedFile(path, COOKED_KIND<SkeletonAsset>, body, "Cooked skeleton");
}

bool readSkeleton(const std::filesystem::path& path, SkeletonAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<SkeletonAsset>, "skeleton", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    SkeletonAsset skeleton;
    uint64_t boneCount = 0;
    std::vector<BoneRecord> records;
    bool read = r.raw(boneCount) && r.bulk(records, boneCount)
        && r.bulk(skeleton.inverseBind, boneCount) && r.bulk(skeleton.bindPose, boneCount);
    skeleton.bones.resize(records.size());
    for (size_t i = 0; read && i < records.size(); ++i) {
        skeleton.bones[i].parent = records[i].parent;
        read                     = r.chars(skeleton.bones[i].name, records[i].nameLen);
    }
    if (!read || r.left() != 0) {
        LOG_ERROR("Cooked skeleton '%s': its counts and its length disagree", p.c_str());
        return false;
    }
    if (!isSound(findSkeletonFault(skeleton), "skeleton", path)) return false;

    out.bones       = std::move(skeleton.bones);
    out.inverseBind = std::move(skeleton.inverseBind);
    out.bindPose    = std::move(skeleton.bindPose);
    return true;
}

bool writeAnimationClip(const std::filesystem::path& path, const AnimationClipAsset& clip) {
    // Refused and not repaired, because a moved marker or a cut channel would make a different clip.
    if (!isSound(findClipFault(clip), "clip", path)) return false;

    uint64_t markerNameBytes = 0;
    for (const ClipMarker& marker : clip.markers) markerNameBytes += marker.name.size();

    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(static_cast<uint64_t>(clip.bones.size()));
    w.raw(clip.duration);
    w.raw(static_cast<uint64_t>(clip.positionTimes.size()));
    w.raw(static_cast<uint64_t>(clip.positions.size()));
    w.raw(static_cast<uint64_t>(clip.rotationTimes.size()));
    w.raw(static_cast<uint64_t>(clip.rotations.size()));
    w.raw(static_cast<uint64_t>(clip.scaleTimes.size()));
    w.raw(static_cast<uint64_t>(clip.scales.size()));
    w.raw(static_cast<uint32_t>(clip.skeleton.size()));
    w.raw(static_cast<uint64_t>(clip.markers.size()));
    w.raw(markerNameBytes);
    w.bulk(clip.bones);
    w.bulk(clip.positionTimes);
    w.bulk(clip.positions);
    w.bulk(clip.rotationTimes);
    w.bulk(clip.rotations);
    w.bulk(clip.scaleTimes);
    w.bulk(clip.scales);
    w.chars(clip.skeleton);
    for (const ClipMarker& marker : clip.markers) {
        w.raw(MarkerRecord{marker.time, static_cast<uint32_t>(marker.name.size())});
    }
    for (const ClipMarker& marker : clip.markers) w.chars(marker.name);
    return writeCookedFile(path, COOKED_KIND<AnimationClipAsset>, body, "Cooked clip");
}

bool readAnimationClip(const std::filesystem::path& path, AnimationClipAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<AnimationClipAsset>, "clip", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    AnimationClipAsset clip;
    uint64_t boneCount         = 0;
    uint64_t positionTimeCount = 0;
    uint64_t positionCount     = 0;
    uint64_t rotationTimeCount = 0;
    uint64_t rotationCount     = 0;
    uint64_t scaleTimeCount    = 0;
    uint64_t scaleCount        = 0;
    uint32_t skeletonNameLen = 0;
    uint64_t markerCount     = 0;
    uint64_t markerNameBytes = 0;
    std::vector<MarkerRecord> records;
    bool read = r.raw(boneCount) && r.raw(clip.duration)
        && r.raw(positionTimeCount) && r.raw(positionCount)
        && r.raw(rotationTimeCount) && r.raw(rotationCount)
        && r.raw(scaleTimeCount) && r.raw(scaleCount)
        && r.raw(skeletonNameLen) && r.raw(markerCount) && r.raw(markerNameBytes)
        && r.bulk(clip.bones, boneCount)
        && r.bulk(clip.positionTimes, positionTimeCount) && r.bulk(clip.positions, positionCount)
        && r.bulk(clip.rotationTimes, rotationTimeCount) && r.bulk(clip.rotations, rotationCount)
        && r.bulk(clip.scaleTimes, scaleTimeCount) && r.bulk(clip.scales, scaleCount)
        && r.chars(clip.skeleton, skeletonNameLen) && r.bulk(records, markerCount);
    clip.markers.resize(records.size());
    uint64_t nameBytes = 0;
    for (size_t i = 0; read && i < records.size(); ++i) {
        clip.markers[i].time = records[i].time;
        read                 = r.chars(clip.markers[i].name, records[i].nameLen);
        nameBytes += records[i].nameLen;
    }
    if (!read || nameBytes != markerNameBytes || r.left() != 0) {
        LOG_ERROR("Cooked clip '%s': its counts and its length disagree", p.c_str());
        return false;
    }

    // Two damaged counts can cancel each other out in the sizes, and the sampler indexes these arrays directly.
    if (!isSound(findClipFault(clip), "clip", path)) return false;

    out.skeleton      = std::move(clip.skeleton);
    out.duration      = clip.duration;
    out.bones         = std::move(clip.bones);
    out.markers       = std::move(clip.markers);
    out.positionTimes = std::move(clip.positionTimes);
    out.positions     = std::move(clip.positions);
    out.rotationTimes = std::move(clip.rotationTimes);
    out.rotations     = std::move(clip.rotations);
    out.scaleTimes    = std::move(clip.scaleTimes);
    out.scales        = std::move(clip.scales);
    return true;
}

bool writeAudioClip(const std::filesystem::path& path, const AudioClipAsset& audio) {
    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(audio.sampleRate());
    w.raw(audio.channels());
    w.raw(static_cast<uint64_t>(audio.sampleCount()));
    w.bulk(audio.samples());
    return writeCookedFile(path, COOKED_KIND<AudioClipAsset>, body, "Cooked sound");
}

namespace {

enum class SoundPart { Whole, Length };

bool readSoundPart(const std::filesystem::path& path, SoundPart part, AudioClipAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<AudioClipAsset>, "sound", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    uint32_t rate     = 0;
    uint32_t channels = 0;
    uint64_t sampleCount = 0;
    std::vector<int16_t> samples;
    if (!r.raw(rate) || !r.raw(channels) || !r.raw(sampleCount)
        || r.left() % sizeof(int16_t) != 0 || r.left() / sizeof(int16_t) != sampleCount
        || (part == SoundPart::Whole && !r.bulk(samples, sampleCount))) {
        LOG_ERROR("Cooked sound '%s': its counts and its length disagree", p.c_str());
        return false;
    }
    Audio::Clip clip;
    const std::string fault = part == SoundPart::Whole
        ? Audio::Clip::make(rate, channels, std::move(samples), clip)
        : Audio::Clip::makeUnheard(rate, channels, sampleCount, clip);
    if (!isSound(fault, "sound", path)) return false;

    static_cast<Audio::Clip&>(out) = std::move(clip);
    return true;
}

} // namespace

bool readAudioClip(const std::filesystem::path& path, AudioClipAsset& out) {
    return readSoundPart(path, SoundPart::Whole, out);
}

bool readAudioClipLength(const std::filesystem::path& path, AudioClipAsset& out) {
    return readSoundPart(path, SoundPart::Length, out);
}

bool writeFont(const std::filesystem::path& path, const FontAsset& font) {
    if (!isSound(findFontFault(font), "font", path)) return false;

    std::vector<uint8_t> body;
    ByteWriter w(body);
    w.raw(font.pixelHeight);
    w.raw(font.ascent);
    w.raw(font.descent);
    w.raw(font.lineHeight);
    w.raw(font.atlasWidth);
    w.raw(font.atlasHeight);
    w.raw(font.glyphs);
    w.raw(static_cast<uint64_t>(font.kerning.size()));
    w.bulk(font.kerning);
    w.raw(static_cast<uint64_t>(font.atlasPixels.size()));
    w.bulk(font.atlasPixels);
    return writeCookedFile(path, COOKED_KIND<FontAsset>, body, "Cooked font");
}

bool readFont(const std::filesystem::path& path, FontAsset& out) {
    const std::string p = path.string();
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, COOKED_KIND<FontAsset>, "font", payloadBytes)) return false;

    ByteReader r(is, payloadBytes);
    FontAsset font;
    uint64_t kerningCount = 0;
    uint64_t pixelBytes   = 0;
    if (!r.raw(font.pixelHeight) || !r.raw(font.ascent) || !r.raw(font.descent) || !r.raw(font.lineHeight)
        || !r.raw(font.atlasWidth) || !r.raw(font.atlasHeight) || !r.raw(font.glyphs)
        || !r.raw(kerningCount) || !r.bulk(font.kerning, kerningCount)
        || !r.raw(pixelBytes) || !r.bulk(font.atlasPixels, pixelBytes) || r.left() != 0) {
        LOG_ERROR("Cooked font '%s': its counts and its length disagree", p.c_str());
        return false;
    }
    if (!isSound(findFontFault(font), "font", path)) return false;

    out.pixelHeight = font.pixelHeight;
    out.ascent      = font.ascent;
    out.descent     = font.descent;
    out.lineHeight  = font.lineHeight;
    out.atlasWidth  = font.atlasWidth;
    out.atlasHeight = font.atlasHeight;
    out.glyphs      = font.glyphs;
    out.kerning     = std::move(font.kerning);
    out.atlasPixels = std::move(font.atlasPixels);
    return true;
}

namespace {

bool readBody(
    const std::filesystem::path& path,
    uint16_t kind,
    const char* what,
    std::vector<uint8_t>& body
) {
    std::ifstream is;
    uint64_t payloadBytes = 0;
    if (!openCookedRead(is, path, kind, what, payloadBytes)) return false;
    ByteReader r(is, payloadBytes);
    std::vector<uint8_t> read;
    if (!r.bulk(read, payloadBytes) || r.left() != 0) {
        LOG_ERROR("Cooked %s '%s': its body does not read", what, path.string().c_str());
        return false;
    }
    body = std::move(read);
    return true;
}

} // namespace

bool writeMaterial(const std::filesystem::path& path, const std::string& document) {
    const std::vector<uint8_t> body(document.begin(), document.end());
    return writeCookedFile(path, COOKED_KIND<MaterialAsset>, body, "Cooked material");
}

bool readMaterial(const std::filesystem::path& path, std::string& document) {
    std::vector<uint8_t> body;
    if (!readBody(path, COOKED_KIND<MaterialAsset>, "material", body)) return false;
    document.assign(body.begin(), body.end());
    return true;
}

bool writeTerrain(const std::filesystem::path& path, const std::vector<uint8_t>& body) {
    return writeCookedFile(path, COOKED_KIND<TerrainAsset>, body, "Cooked terrain");
}

bool readTerrain(const std::filesystem::path& path, std::vector<uint8_t>& body) {
    return readBody(path, COOKED_KIND<TerrainAsset>, "terrain", body);
}

} // namespace Vkm::Engine::AssetCook
