#define VKM_LOG_CATEGORY "IO"

#include "io/asset/terrain_file.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "vkm_log/logger.h"

#include "io/asset/byte_stream.h"
#include "io/whole_file_write.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::TerrainFile {

namespace {

void writeName(ByteWriter& w, const std::string& value) {
    w.raw(static_cast<uint32_t>(value.size()));
    w.chars(value);
}

bool readName(ByteReader& r, std::string& value) {
    uint32_t length = 0;
    // chars() refuses a length that goes past the end.
    return r.raw(length) && r.chars(value, length);
}

template<typename Asset>
std::string nameOf(
    const Handle<Asset>& handle,
    const std::string& unresolved,
    const ResourceManager& resources,
    const char* what
) {
    if (!handle) return unresolved;
    const Asset* asset = resources.tryGet(handle);
    if (!asset || asset->isHidden() || asset->name().empty()) {
        LOG_WARNING("Terrain: a %s it names has no name to keep, so is dropped", what);
        return {};
    }
    return asset->name();
}

} // namespace

std::vector<uint8_t> encode(const TerrainAsset& terrain, const ResourceManager& resources) {
    std::vector<uint8_t> out;
    ByteWriter w(out);
    w.raw(terrain.resolution);
    w.raw(terrain.size);
    for (size_t i = 0; i < terrain.layers.size(); ++i) {
        writeName(w, nameOf(terrain.layers[i], terrain.unresolvedLayers[i], resources, "layer material"));
    }
    for (const float tiling : terrain.layerTiling) w.raw(tiling);
    w.bulk(terrain.heights);
    w.bulk(terrain.weights);
    w.raw(static_cast<uint32_t>(terrain.foliage.size()));
    for (const TerrainFoliage& layer : terrain.foliage) {
        w.raw(static_cast<uint32_t>(layer.parts.size()));
        for (const TerrainPlantPart& part : layer.parts) {
            writeName(w, nameOf(part.mesh, part.unresolvedMesh, resources, "plant mesh"));
            writeName(w, nameOf(part.material, part.unresolvedMaterial, resources, "plant material"));
            w.raw(part.local);
        }
        w.raw(layer.perSquareMeter);
        w.raw(layer.minScale);
        w.raw(layer.maxScale);
        w.raw(layer.maxDistance);
        w.raw(layer.seed);
        w.raw(static_cast<uint8_t>(layer.castShadows ? 1 : 0));
        // A layer that was never painted has no density map, and the file always has one.
        if (layer.density.empty()) {
            w.bulk(std::vector<uint8_t>(terrain.vertexCount(), 0));
        } else {
            w.bulk(layer.density);
        }
    }
    return out;
}

namespace {

// Each reads one part of the body. It returns why the body is refused, or an empty string.

std::string readGrid(ByteReader& r, TerrainAsset& terrain) {
    if (!r.raw(terrain.resolution) || !r.raw(terrain.size)) return "cut short in its grid";
    if (!TerrainAsset::validResolution(terrain.resolution)) {
        return "a resolution of " + std::to_string(terrain.resolution) + ", not 2^n + 1 within bounds";
    }
    if (!std::isfinite(terrain.size) || terrain.size <= 0.0f) return "a size that is not a positive length";
    return {};
}

std::string readLayers(ByteReader& r, TerrainAsset& terrain, Names& names) {
    for (std::string& layer : names.layers) {
        if (!readName(r, layer)) return "cut short in its layers";
    }
    for (float& tiling : terrain.layerTiling) {
        if (!r.raw(tiling) || !std::isfinite(tiling) || tiling <= 0.0f) {
            return "a layer's tiling that is not a positive length";
        }
    }
    return {};
}

std::string readSurface(ByteReader& r, TerrainAsset& terrain) {
    const size_t vertices = terrain.vertexCount();
    if (!r.bulk(terrain.heights, vertices)
        || !r.bulk(terrain.weights, vertices * TerrainAsset::WEIGHTS_PER_VERTEX)) {
        return "cut short in its heights or weights";
    }
    const bool numbers = std::all_of(
        terrain.heights.begin(),
        terrain.heights.end(),
        [](float h) { return std::isfinite(h); }
    );
    return numbers ? std::string{} : "a height that is not a number";
}

std::string readFoliageLayer(
    ByteReader& r,
    size_t vertices,
    TerrainFoliage& layer,
    std::vector<std::pair<std::string, std::string>>& parts
) {
    uint32_t count = 0;
    // Each part holds at least its matrix.
    if (!r.raw(count) || count > r.left() / sizeof(glm::mat4)) return "a plant of more parts than its file holds";
    layer.parts.resize(count);
    parts.resize(count);
    for (uint32_t p = 0; p < count; ++p) {
        if (!readName(r, parts[p].first) || !readName(r, parts[p].second) || !r.raw(layer.parts[p].local)) {
            return "cut short in a plant";
        }
        const float* local = &layer.parts[p].local[0][0];
        if (!std::all_of(local, local + 16, [](float v) { return std::isfinite(v); })) {
            return "a plant part placed by a matrix that is not numbers";
        }
    }
    uint8_t casts = 0;
    if (!r.raw(layer.perSquareMeter) || !r.raw(layer.minScale) || !r.raw(layer.maxScale)
        || !r.raw(layer.maxDistance) || !r.raw(layer.seed) || !r.raw(casts)
        || !r.bulk(layer.density, vertices)) {
        return "cut short in a foliage layer";
    }
    layer.castShadows = casts != 0;
    const bool scales = std::isfinite(layer.minScale) && std::isfinite(layer.maxScale)
        && layer.minScale > 0.0f && layer.minScale <= layer.maxScale;
    if (!std::isfinite(layer.perSquareMeter) || layer.perSquareMeter < 0.0f || !scales
        || !std::isfinite(layer.maxDistance) || layer.maxDistance < 0.0f) {
        return "a foliage layer whose density, sizes or draw distance are no lengths";
    }
    return {};
}

std::string readFoliage(ByteReader& r, TerrainAsset& terrain, Names& names) {
    uint32_t count = 0;
    if (!r.raw(count) || count > TerrainAsset::MAX_FOLIAGE) {
        return "more foliage layers than a terrain holds, or none said";
    }
    terrain.foliage.resize(count);
    names.plants.resize(count);
    for (uint32_t f = 0; f < count; ++f) {
        std::string why = readFoliageLayer(r, terrain.vertexCount(), terrain.foliage[f], names.plants[f]);
        if (!why.empty()) return why;
    }
    return {};
}

} // namespace

Decoded decode(const uint8_t* bytes, size_t size) {
    ByteReader   r(bytes, size);
    Decoded      read;
    std::string& error = read.error;
    error = readGrid(r, read.terrain);
    if (error.empty()) error = readLayers(r, read.terrain, read.names);
    if (error.empty()) error = readSurface(r, read.terrain);
    if (error.empty()) error = readFoliage(r, read.terrain, read.names);
    if (error.empty() && r.left() != 0) error = "bytes past its end";
    if (!error.empty()) {
        Decoded refused;
        refused.error = std::move(error);
        return refused;
    }
    return read;
}

void resolve(TerrainAsset& terrain, const Names& names, const ResourceManager& resources) {
    // An empty name means no asset, even if the graph holds something under it.
    const auto material = [&](const std::string& n) {
        return n.empty() ? MaterialHandle{} : resources.findByName<MaterialAsset>(n);
    };
    const auto mesh = [&](const std::string& n) {
        return n.empty() ? MeshHandle{} : resources.findByName<MeshAsset>(n);
    };
    const auto keep = [](const auto& handle, const std::string& name) {
        return handle ? std::string() : name;
    };
    for (size_t i = 0; i < terrain.layers.size(); ++i) {
        terrain.layers[i]           = material(names.layers[i]);
        terrain.unresolvedLayers[i] = keep(terrain.layers[i], names.layers[i]);
    }
    for (size_t f = 0; f < terrain.foliage.size() && f < names.plants.size(); ++f) {
        std::vector<TerrainPlantPart>& parts = terrain.foliage[f].parts;
        for (size_t p = 0; p < parts.size() && p < names.plants[f].size(); ++p) {
            parts[p].mesh               = mesh(names.plants[f][p].first);
            parts[p].material           = material(names.plants[f][p].second);
            parts[p].unresolvedMesh     = keep(parts[p].mesh, names.plants[f][p].first);
            parts[p].unresolvedMaterial = keep(parts[p].material, names.plants[f][p].second);
        }
    }
}

bool write(const std::filesystem::path& path, const TerrainAsset& terrain, const ResourceManager& resources) {
    const std::vector<uint8_t> body = encode(terrain, resources);
    WholeFileWrite file(path, std::ios::binary, "Terrain");
    if (!file) return false;
    std::ofstream& out = file.stream();
    out.write(MAGIC, sizeof(MAGIC));
    out.write(reinterpret_cast<const char*>(&VERSION), sizeof(VERSION));
    out.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
    return file.commit();
}

Body readBody(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    char     magic[sizeof(MAGIC)] = {};
    uint32_t version = 0;
    in.read(magic, sizeof(magic));
    in.read(reinterpret_cast<char*>(&version), sizeof(version));
    Body body;
    if (!in.is_open()) {
        body.error = "cannot be opened";
    } else if (!in || std::memcmp(magic, MAGIC, sizeof(MAGIC)) != 0) {
        body.error = "is not a terrain file";
    } else if (version != VERSION) {
        body.error = "is version " + std::to_string(version)
            + ", where this build reads " + std::to_string(VERSION);
    } else if (!readRest(in, body.bytes)) {
        body.error = "cannot be read";
    }
    if (!body.error.empty()) body.bytes.clear();
    return body;
}

} // namespace Vkm::Engine::TerrainFile
