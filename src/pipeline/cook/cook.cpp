#define VKM_LOG_CATEGORY "COOK"

#include "cook/cook.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"

#include "base/fnv1a.h"
#include "base/reflect/enum_names.h"
#include "cook/font/font_bake.h"
#include "cook/import_settings.h"
#include "cook/mesh_gpu_order.h"
#include "cook/texture/texture_bake.h"
#include "import/audio_import.h"
#include "import/model/model_import.h"
#include "import/model/source_model.h"
#include "import/texture_import.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/material_file.h"
#include "io/asset/terrain_file.h"
#include "io/json/json_file.h"
#include "io/list_files.h"
#include "io/whole_file_write.h"
#include "mesh/lod_generator.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine::Cook {

namespace {

std::mutex                                                   g_locksMutex;  ///< Held while a file's lock is looked up.
std::map<std::filesystem::path, std::unique_ptr<std::mutex>> g_fileLocks;   ///< One for each source file and each picture inside a model, held while it is cooked, and one for each cooked file, held while it is made. The source's is taken first.

std::mutex& lockOf(const std::filesystem::path& path) {
    const std::lock_guard<std::mutex> lock(g_locksMutex);
    std::unique_ptr<std::mutex>& fileLock = g_fileLocks[path];
    if (!fileLock) fileLock = std::make_unique<std::mutex>();
    return *fileLock;
}

struct FileCook {
    AssetFolder&                               folder;
    std::filesystem::path                      root      = folder.root();  ///< When another project is open at the end, nothing is kept.
    std::vector<TableRow>                      rows      = {};
    std::vector<std::string>                   inputs    = {};             ///< Each file that was read, and each that was looked for and does not exist.
    std::unordered_map<std::string, FileStamp> stamps    = {};             ///< Each input, as it was when read. A file that does not exist has no entry.
    bool                                       complete  = true;           ///< False when some part could not be cooked.
    bool                                       unwritten = false;          ///< Some cooked file was made, and could not be written to the disk.
};

std::string nameOf(const AssetFolder& folder, const std::filesystem::path& file) {
    return file.lexically_normal().lexically_relative(folder.root().lexically_normal()).generic_string();
}

bool isInput(const FileCook& cook, const std::string& file) {
    return std::find(cook.inputs.begin(), cook.inputs.end(), file) != cook.inputs.end();
}

void addInput(FileCook& cook, const std::string& file, const std::optional<FileStamp>& stamp) {
    if (isInput(cook, file)) return;
    cook.inputs.push_back(file);
    if (stamp) cook.stamps[file] = *stamp;
}

// Call it before the files are read, or a save in between goes unnoticed.
void stamp(FileCook& cook, const std::vector<std::string>& inputs) {
    for (const std::string& input : inputs) {
        if (!isInput(cook, input)) addInput(cook, input, FileStamp::of(cook.folder.resolve(input)));
    }
}

// Add the files that the parser read to inputs, also when the parsing fails.
std::shared_ptr<const SourceModel> readModel(
    FileCook& cook,
    const std::string& file,
    std::vector<std::string>& inputs
) {
    const ModelParse parse = parseSourceModel(cook.folder.resolve(file).string(), file);
    // The parse can be a kept one that was asked for under another path, so the files are named from the model's folder.
    const std::filesystem::path parsed = parse.files.front().path.lexically_normal().parent_path();
    const std::filesystem::path beside = std::filesystem::path(file).parent_path();
    for (const SourceFile& read : parse.files) {
        const std::filesystem::path from = read.path.lexically_normal().lexically_relative(parsed);
        // A file on another Windows drive has no relative path.
        const std::filesystem::path named = from.empty() ? read.path : beside / from;
        inputs.push_back(named.lexically_normal().generic_string());
        addInput(cook, inputs.back(), read.stamp);
    }
    return parse.model;
}

bool areInputsAsStamped(const FileCook& cook) {
    return std::all_of(cook.inputs.begin(), cook.inputs.end(), [&](const std::string& input) {
        const auto read = cook.stamps.find(input);
        const bool held = read != cook.stamps.end();
        return isAsStamped(cook.folder.resolve(input), held ? std::optional(read->second) : std::nullopt);
    });
}

// @p findFault says why an asset cannot be written on any disk, and is null for a kind that always can.
template<typename Asset>
bool put(
    FileCook& cook,
    const std::filesystem::path& path,
    const Asset& asset,
    bool (*write)(const std::filesystem::path&, const Asset&),
    std::string (*findFault)(const Asset&) = nullptr
) {
    if (write(path, asset)) return true;
    if (!findFault || findFault(asset).empty()) cook.unwritten = true;
    return false;
}

template<typename Write>
bool writeCooked(FileCook& cook, const TableRow& row, const std::filesystem::path& made, Write&& write) {
    if (!write(made)) return false;
    // The row says what the stamped inputs give, so it must not get a file made from newer ones.
    if (areInputsAsStamped(cook)) return true;
    LOG_ERROR("%s: a file it is made from was saved meanwhile; the next ask cooks it again", row.name.c_str());
    std::error_code ec;
    std::filesystem::remove(made, ec);
    return false;
}

bool putInPlace(FileCook& cook, const TableRow& row, const std::filesystem::path& made) {
    const std::error_code refused = cook.folder.putCooked(made, cook.folder.cookedFile(row.cooked), row.kind);
    if (!refused) return true;
    LOG_ERROR("%s: its cooked file cannot be put in place (%s)", row.name.c_str(), refused.message().c_str());
    cook.unwritten = true;
    return false;
}

template<typename Write>
bool makeKeyed(FileCook& cook, const TableRow& row, Write&& write) {
    const std::filesystem::path path = cook.folder.cookedFile(row.cooked);
    // Assets with the same key share the file, so one of them makes it and the others wait.
    const std::lock_guard<std::mutex> lock(lockOf(path));
    if (AssetCook::isCookedCurrent(row.kind, path)) return true;
    const std::filesystem::path made = WholeFileWrite::temporaryFor(path);
    return writeCooked(cook, row, made, write) && putInPlace(cook, row, made);
}

// The key is the hash of the file that is made. So a part that a new export left as it was keeps its file, and all that is made from that.
template<typename Write>
bool makePart(FileCook& cook, TableRow& row, Write&& write) {
    const std::optional<TableRow> last = cook.folder.find(row.name, row.use);
    if (last && last->read == row.read) row.cooked = last->cooked;
    const std::filesystem::path path = cook.folder.cookedFile(row.cooked);
    if (AssetCook::isCookedCurrent(row.kind, path)) return true;
    const std::filesystem::path made = WholeFileWrite::temporaryFor(path);
    if (!writeCooked(cook, row, made, write)) return false;
    const std::optional<FileStamp> bytes = FileStamp::of(made);
    if (!bytes) {
        LOG_ERROR("%s: its cooked file cannot be read back", row.name.c_str());
        cook.unwritten = true;
        return false;
    }
    row.cooked = bytes->hash;
    return putInPlace(cook, row, made);
}

// A row without a key is a part of the model that was just parsed.
template<typename Write>
bool addRow(FileCook& cook, TableRow& row, Write&& write) {
    row.read = inputsKey(row, cook.stamps);
    const bool made = row.cooked == 0 ? makePart(cook, row, write) : makeKeyed(cook, row, write);
    if (made) cook.rows.push_back(row);
    else      cook.complete = false;
    return made;
}

struct ModelFile {
    const SourceModel&       source;
    std::string              file;
    std::vector<std::string> inputs;    ///< The files that the parser read.
    ImportSettings           settings;
    Rig                      rig;
};

// The levels of a mesh that is cooked already, which full gives.
void cookLevels(
    FileCook& cook,
    const TableRow& mesh,
    const std::vector<float>& shares,
    const std::function<const MeshAsset&()>& full
) {
    TableRow level = mesh;
    level.inputs.push_back(AssetName::settingsOf(AssetName::fileOf(mesh.name)));
    // From where a level is drawn depends on those before it, so each key has every share.
    const uint64_t listed = fnv1a64Bytes(shares.data(), shares.size() * sizeof(float));
    std::vector<MeshAsset> levels;
    for (size_t i = 0; i < shares.size(); ++i) {
        level.name   = AssetName::level(mesh.name, static_cast<uint32_t>(i + 1));
        level.cooked = cookedKey(mesh.kind, mesh.use, {mesh.cooked, listed, i});
        addRow(cook, level, [&](const std::filesystem::path& path) {
            if (levels.empty()) levels = makeLevels(full(), shares);
            if (levels[i].vertices.empty()) return false;
            if (!std::isfinite(levels[i].drawnFrom)) {
                const bool skinned = !levels[i].skin.empty();
                LOG_WARNING(
                    "%s%s is never drawn: %s",
                    level.name.c_str(),
                    mesh.use == LIGHTMAP_USE ? " with lightmap coordinates" : "",
                    skinned ? "a skinned mesh cannot be made coarser" : "it is hardly coarser than what is drawn before it"
                );
            }
            return put(cook, path, levels[i], &AssetCook::writeMesh, &findMeshFault);
        });
    }
}

// make gives a mesh without vertices when there is none, which it logs.
bool cookMesh(
    FileCook& cook,
    TableRow& row,
    const ImportSettings& settings,
    const std::function<MeshAsset()>& make
) {
    MeshAsset mesh;
    const auto made = [&]() -> const MeshAsset& {
        const std::filesystem::path cooked = cook.folder.cookedFile(row.cooked);
        const bool cookedBefore = mesh.vertices.empty() && AssetCook::isCookedCurrent(row.kind, cooked)
            && AssetCook::readMesh(cooked, mesh);
        if (!cookedBefore && mesh.vertices.empty()) mesh = make();
        return mesh;
    };
    const bool added = addRow(cook, row, [&](const std::filesystem::path& path) {
        return !made().vertices.empty() && put(cook, path, mesh, &AssetCook::writeMesh, &findMeshFault);
    });
    const auto shares = settings.lods.find(AssetName::partOf(row.name));
    if (added && shares != settings.lods.end()) cookLevels(cook, row, shares->second, made);
    return added;
}

// The charts hold the name of the mesh (MeshAsset::chartsOf), so two meshes alike do not share them.
TableRow unwrappedRow(const TableRow& plain) {
    TableRow row = plain;
    row.use    = LIGHTMAP_USE;
    row.cooked = cookedKey(row.kind, row.use, {plain.cooked, fnv1a64(plain.name)});
    return row;
}

void cookMeshes(FileCook& cook, const ModelFile& model) {
    for (size_t i = 0; i < model.source.meshes.size(); ++i) {
        if (model.source.meshes[i].geometry.vertices.empty()) continue;
        const int index = static_cast<int>(i);
        TableRow row{AssetName::mesh(model.file, index), {}, AssetType::Mesh, 0, model.inputs};
        const bool added = cookMesh(cook, row, model.settings, [&] {
            MeshAsset mesh = buildMesh(model.source, model.file, index, model.rig);
            optimizeMeshForGpu(mesh);
            return mesh;
        });
        // A mesh that was unwrapped is not unwrapped again, so levels that it got since are made here, from its cooked file.
        TableRow unwrapped = unwrappedRow(row);
        if (!added || !AssetCook::isCookedCurrent(unwrapped.kind, cook.folder.cookedFile(unwrapped.cooked))) continue;
        cookMesh(cook, unwrapped, model.settings, [] { return MeshAsset{}; });
    }
    for (const auto& [part, shares] : model.settings.lods) {
        const std::string name = model.file + ":" + part;
        const auto isPart = [&](const TableRow& row) { return row.name == name; };
        // A level has none of its own.
        const bool isLevel = !AssetName::levelSource(name).empty();
        if (!isLevel && std::any_of(cook.rows.begin(), cook.rows.end(), isPart)) continue;
        LOG_WARNING(
            "%s: its levels of '%s' name no mesh of the file",
            AssetName::settingsOf(model.file).c_str(),
            part.c_str()
        );
    }
}

void cookMaterials(FileCook& cook, const ModelFile& model) {
    for (size_t i = 0; i < model.source.materials.size(); ++i) {
        const int index = static_cast<int>(i);
        TableRow row{AssetName::material(model.file, index), {}, AssetType::Material, 0, model.inputs};
        addRow(cook, row, [&](const std::filesystem::path& path) {
            nlohmann::json document = materialDocument(model.source, model.file, index);
            tidyNumbers(document, "Material");
            return put(cook, path, document.dump(), &AssetCook::writeMaterial);
        });
    }
}

void cookRig(FileCook& cook, const ModelFile& model) {
    if (model.rig.skeleton.bones.empty()) return;
    TableRow row{AssetName::skeleton(model.file), {}, AssetType::Skeleton, 0, model.inputs};
    addRow(cook, row, [&](const std::filesystem::path& path) {
        return put(cook, path, model.rig.skeleton, &AssetCook::writeSkeleton, &findSkeletonFault);
    });
}

// Add the files of the rig to inputs, but not its settings, which do not affect a skeleton.
ClipRig clipRig(
    FileCook& cook,
    const std::string& clip,
    const std::string& named,
    const Rig& own,
    std::vector<std::string>& inputs
) {
    const std::string file = AssetName::fileOf(clip);
    if (named.empty()) {
        if (own.skeleton.bones.empty()) {
            LOG_ERROR(
                "%s: the file has no rig of its own, and its settings name none (%s)",
                clip.c_str(),
                AssetName::settingsOf(file).c_str()
            );
        }
        return {own.skeleton, AssetName::skeleton(file)};
    }
    const std::string rigFile = AssetName::fileOf(named);
    const std::shared_ptr<const SourceModel> model = readModel(cook, rigFile, inputs);
    if (!model) return {};
    return {buildRig(*model, rigFile).skeleton, named};
}

void cookClip(FileCook& cook, const ModelFile& model, int index) {
    const std::string name = AssetName::clip(model.file, index);
    const auto set = model.settings.clips.find(AssetName::partOf(name));
    const ImportSettings::Clip clip = set != model.settings.clips.end()
        ? set->second
        : ImportSettings::Clip{};

    std::vector<std::string> inputs = model.inputs;
    inputs.push_back(AssetName::settingsOf(model.file));
    const ClipRig rig = clipRig(cook, name, clip.rig, model.rig, inputs);
    if (rig.skeleton.bones.empty()) {
        cook.complete = false;
        return;
    }
    TableRow row{name, {}, AssetType::AnimationClip, 0, inputs};
    addRow(cook, row, [&](const std::filesystem::path& path) {
        const AnimationClipAsset made = buildClip(model.source, model.file, index, rig, clip.markers);
        return !made.bones.empty() && put(cook, path, made, &AssetCook::writeAnimationClip, &findClipFault);
    });
}

void cookClips(FileCook& cook, const ModelFile& model) {
    std::set<std::string> parts;
    for (size_t i = 0; i < model.source.clips.size(); ++i) {
        const int index = static_cast<int>(i);
        cookClip(cook, model, index);
        parts.insert(AssetName::partOf(AssetName::clip(model.file, index)));
    }
    for (const auto& [part, clip] : model.settings.clips) {
        if (parts.count(part) > 0) continue;
        LOG_WARNING(
            "%s: its settings of '%s' name no clip of the file",
            AssetName::settingsOf(model.file).c_str(),
            part.c_str()
        );
    }
}

// What the file has and no asset keeps.
void logUnread(const FileCook& cook, const ModelFile& model) {
    if (model.source.vertexColors) LOG_WARNING("%s: the colors of its vertices are not read", model.file.c_str());
    for (const SourceImage& image : model.source.images) {
        if (!image.sharp) continue;
        const std::string name = imageName(image, model.file);
        // An image inside the model has no settings.
        const bool inside = !AssetName::partOf(name).empty();
        const ImportSettings own = inside ? ImportSettings{} : ImportSettings::of(cook.folder.resolve(name), false);
        if (own.filter == TextureFilterOverride::Nearest) continue;
        LOG_WARNING(
            "Image '%s' is smoothed, though its model asks for sharp pixels. It needs a file of its own, with "
            "\"filter\": \"nearest\" in the .import beside it",
            name.c_str()
        );
    }
}

bool cookModel(FileCook& cook, const std::string& file) {
    std::vector<std::string> inputs;
    const std::shared_ptr<const SourceModel> parsed = readModel(cook, file, inputs);
    if (!parsed) return false;
    stamp(cook, {AssetName::settingsOf(file)});

    const ImportSettings settings = ImportSettings::of(cook.folder.resolve(file));
    const ModelFile      model{*parsed, file, std::move(inputs), settings, buildRig(*parsed, file)};
    cookMeshes(cook, model);
    cookMaterials(cook, model);
    cookRig(cook, model);
    cookClips(cook, model);
    logUnread(cook, model);
    return cook.complete;
}

struct DecodedImage {
    uint64_t    bytes = 0;  ///< The hash of the image's file, also of one inside a model. 0 when there is none.
    std::string fault;      ///< Why it did not decode, or empty.
};

uint64_t stampedHash(const FileCook& cook, const std::string& input) {
    const auto read = cook.stamps.find(input);
    return read == cook.stamps.end() ? 0 : read->second.hash;
}

// Add each file that is read to inputs.
DecodedImage decodeImage(
    FileCook& cook,
    const std::string& name,
    TextureUsage usage,
    TextureAsset& out,
    std::vector<std::string>& inputs
) {
    const std::string file = AssetName::fileOf(name);
    if (AssetName::partOf(name).empty()) {
        inputs.push_back(file);
        stamp(cook, {file});
        return {stampedHash(cook, file), decodeTextureFile(cook.folder.resolve(file).string(), usage, out)};
    }
    const std::shared_ptr<const SourceModel> model = readModel(cook, file, inputs);
    if (!model) return {0, "its model does not read"};
    for (const SourceImage& image : model->images) {
        if (imageName(image, file) != name) continue;
        const std::vector<unsigned char>& bytes = image.embedded;
        return {fnv1a64Bytes(bytes.data(), bytes.size()), decodeTextureFromMemory(bytes.data(), bytes.size(), usage, out)};
    }
    return {0, "its model carries no image " + AssetName::partOf(name)};
}

bool cookImage(FileCook& cook, const std::string& name, const TextureUse& use) {
    std::vector<std::string> inputs;
    TextureAsset texture;
    const DecodedImage image = decodeImage(cook, name, use.usage, texture, inputs);
    if (!image.fault.empty()) {
        LOG_ERROR("Image '%s' does not decode: %s", name.c_str(), image.fault.c_str());
        return false;
    }
    std::vector<uint64_t> from{image.bytes};
    // An image inside a model has no settings of its own. Those beside a table are for the image's other uses.
    ImportSettings settings;
    if (use.usage == TextureUsage::Table) {
        settings.mips = false;
    } else if (AssetName::partOf(name).empty()) {
        inputs.push_back(AssetName::settingsOf(name));
        stamp(cook, {inputs.back()});
        from.push_back(stampedHash(cook, inputs.back()));
        settings = ImportSettings::of(cook.folder.resolve(name));
    }
    texture.params.wrapS           = settings.wrap;
    texture.params.wrapT           = settings.wrap;
    texture.params.filterOverride  = settings.filter;
    texture.params.generateMipmaps = settings.mips;
    texture.alpha                  = use.alpha;

    TextureAsset normal;
    bool paired = false;
    if (!use.pairedNormal.empty()) {
        const DecodedImage pair = decodeImage(cook, use.pairedNormal, TextureUsage::Normal, normal, inputs);
        from.push_back(pair.bytes);
        paired = pair.fault.empty();
        if (!paired) {
            LOG_WARNING(
                "Image '%s': its normal map '%s' does not decode (%s); baked unpaired",
                name.c_str(),
                use.pairedNormal.c_str(),
                pair.fault.c_str()
            );
        }
    }
    TableRow row{name, rowUse(AssetType::Texture, use), AssetType::Texture, 0, inputs};
    row.cooked = cookedKey(row.kind, row.use, from);
    addRow(cook, row, [&](const std::filesystem::path& path) {
        TextureAsset baked;
        if (!bakeTexture(texture, baked, paired ? &normal : nullptr, settings.compress)) return false;
        return put(cook, path, baked, &AssetCook::writeTexture, &findTextureFault);
    });
    return cook.complete;
}

bool writeSound(FileCook& cook, const std::filesystem::path& source, const std::filesystem::path& path) {
    AudioClipAsset clip;
    return decodeSound(source, clip) && put(cook, path, clip, &AssetCook::writeAudioClip);
}

bool writeMaterial(FileCook& cook, const std::filesystem::path& source, const std::filesystem::path& path) {
    nlohmann::json document;
    return readMaterialFile(source, document)
        && put(cook, path, document.dump(), &AssetCook::writeMaterial);
}

bool writeTerrain(FileCook& cook, const std::filesystem::path& source, const std::filesystem::path& path) {
    const TerrainFile::Body body = TerrainFile::readBody(source);
    if (!body.error.empty()) {
        LOG_ERROR("Terrain %s %s", source.string().c_str(), body.error.c_str());
        return false;
    }
    return put(cook, path, body.bytes, &AssetCook::writeTerrain);
}

bool writeFont(FileCook& cook, const std::filesystem::path& source, const std::filesystem::path& path) {
    FontAsset   font;
    std::string why;
    if (!bakeFont(source, font, why)) {
        LOG_ERROR("Font %s %s", source.string().c_str(), why.c_str());
        return false;
    }
    return put(cook, path, font, &AssetCook::writeFont, &findFontFault);
}

struct SingleAssetKind {
    AssetType kind;
    bool (*write)(FileCook& cook, const std::filesystem::path& source, const std::filesystem::path& cooked);
};

constexpr SingleAssetKind SINGLE_ASSET_KINDS[] = {
    {AssetType::AudioClip, &writeSound},
    {AssetType::Material,  &writeMaterial},
    {AssetType::Terrain,   &writeTerrain},
    {AssetType::Font,      &writeFont},
};

const SingleAssetKind* singleAssetKindOf(const std::string& file) {
    const std::optional<AssetType> kind = AssetName::kindOf(file);
    for (const SingleAssetKind& single : SINGLE_ASSET_KINDS) {
        if (kind == single.kind) return &single;
    }
    return nullptr;
}

bool cooksAlone(const std::string& file) {
    return AssetName::isModel(file) || singleAssetKindOf(file) != nullptr;
}

TableRow singleRow(const SingleAssetKind& single, const std::string& file) {
    return {file, {}, single.kind, 0, {file}};
}

bool cookSingleAsset(FileCook& cook, const SingleAssetKind& single, const std::string& file) {
    TableRow row = singleRow(single, file);
    stamp(cook, row.inputs);
    row.cooked = inputsKey(row, cook.stamps);
    const std::filesystem::path source = cook.folder.resolve(file);
    addRow(cook, row, [&](const std::filesystem::path& path) { return single.write(cook, source, path); });
    return cook.complete;
}

bool cookFileLocked(FileCook& cook, const std::string& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(cook.folder.resolve(file), ec)) {
        stamp(cook, {file});
        LOG_ERROR("%s is not there to cook", file.c_str());
        return false;
    }
    if (AssetName::isModel(file)) return cookModel(cook, file);
    if (const SingleAssetKind* single = singleAssetKindOf(file)) return cookSingleAsset(cook, *single, file);
    LOG_ERROR("%s is no file the cook reads without being told how it is used", file.c_str());
    return false;
}

// The settings are no input of the full mesh, so its row does not show that they list other levels now.
bool hasListedLevels(AssetFolder& folder, const std::string& mesh) {
    const ImportSettings settings = ImportSettings::of(folder.resolve(AssetName::fileOf(mesh)), false);
    const auto shares = settings.lods.find(AssetName::partOf(mesh));
    if (shares == settings.lods.end()) return !folder.contains(AssetName::level(mesh, 1));
    // One cook makes them all, so the last one speaks for the others.
    const auto count = static_cast<uint32_t>(shares->second.size());
    const std::optional<TableRow> last = folder.find(AssetName::level(mesh, count), {});
    return last && folder.isCurrent(*last);
}

bool isCurrent(AssetFolder& folder, const TableRow& row) {
    const bool isFullMesh = row.kind == AssetType::Mesh && AssetName::levelSource(row.name).empty();
    return folder.isCurrent(row) && (!isFullMesh || hasListedLevels(folder, row.name));
}

bool isCookCurrent(AssetFolder& folder, const std::string& file) {
    bool made = false;
    for (const TableRow& row : folder.rows()) {
        // What is cooked for a use is left out, because it is made when it is asked for.
        if (AssetName::fileOf(row.name) != file || !row.use.empty()) continue;
        if (!isCurrent(folder, row)) return false;
        made = true;
    }
    return made && !folder.isIncomplete(file);
}

template<typename Body>
void run(FileCook& cook, const std::string& name, Body&& body) {
    try {
        cook.complete = body();
    } catch (const std::exception& e) {
        LOG_ERROR("The cook of '%s' ended in an exception: %s", name.c_str(), e.what());
        cook.complete = false;
    }
}

void giveUp(const FileCook& cook, AssetType kind, const std::string& name, const std::string& use) {
    TableRow row{name, use, kind, 0, cook.inputs};
    // Without a key it is cooked again at the next request.
    if (!cook.unwritten && areInputsAsStamped(cook)) row.read = inputsKey(row, cook.stamps);
    cook.folder.fail(std::move(row));
}

void putFile(FileCook& cook, const std::string& file) {
    cook.folder.replaceFileRows(file, std::move(cook.rows), cook.stamps);
    // A whole model file has no kind, so it is noted as a mesh.
    if (!cook.complete) giveUp(cook, AssetName::kindOf(file).value_or(AssetType::Mesh), file, {});
}

} // namespace

bool cookAsset(AssetFolder& folder, AssetType type, const std::string& name, const TextureUse& use) {
    if (AssetName::kindOf(name) != type) {
        LOG_ERROR("'%s' names no %s", name.c_str(), Reflect::enumName(type));
        return false;
    }
    const std::string file    = AssetName::fileOf(name);
    const std::string spelled = rowUse(type, use);
    const bool image = type == AssetType::Texture;
    const std::lock_guard<std::mutex> lock(lockOf(folder.resolve(image ? name : file)));
    // While this thread waited, another one may have cooked the file.
    const std::optional<TableRow> current = folder.find(name, spelled);
    if (current && isCurrent(folder, *current)) return true;
    // It was logged when it failed.
    if (folder.failsStill(name, spelled)) return false;

    FileCook cook{folder};
    run(cook, name, [&] { return image ? cookImage(cook, name, use) : cookFileLocked(cook, file); });
    if (folder.root() != cook.root) return false;
    const bool made = std::any_of(cook.rows.begin(), cook.rows.end(), [&](const TableRow& row) {
        return row.name == name && row.use == spelled;
    });
    if (image) folder.addRows(std::move(cook.rows), cook.stamps);
    else       putFile(cook, file);
    if (made) return true;
    giveUp(cook, type, name, spelled);
    // The settings list fewer levels than before, which is no failure.
    if (cook.complete && !AssetName::levelSource(name).empty()) {
        LOG_INFO("%s is gone: the settings of its file list no such level", name.c_str());
        return true;
    }
    LOG_ERROR("%s '%s' was not made from its file", Reflect::enumName(type), name.c_str());
    return false;
}

bool cookFile(AssetFolder& folder, const std::string& file) {
    const std::lock_guard<std::mutex> lock(lockOf(folder.resolve(file)));
    if (folder.failsStill(file, {})) return false;
    FileCook cook{folder};
    run(cook, file, [&] { return cookFileLocked(cook, file); });
    if (folder.root() != cook.root) return false;
    putFile(cook, file);
    return cook.complete;
}

bool cookUnwrapped(AssetFolder& folder, const std::string& name, const UnwrapProgress& progress) {
    const std::optional<TableRow> plain = folder.find(name, {});
    if (!plain || folder.failsStill(name, LIGHTMAP_USE)) return false;

    FileCook cook{folder};
    // An export meanwhile that left this mesh as it was leaves its charts good.
    const auto rowOfSameMesh = [&] {
        std::optional<TableRow> now = folder.find(name, {});
        if (now && now->cooked != plain->cooked) now.reset();
        return now;
    };
    bool ended = false;
    const UnwrapProgress watched = [&] {
        ended = ended || !progress() || !rowOfSameMesh();
        return !ended;
    };
    TableRow row = unwrappedRow(*plain);
    // Its key is the plain mesh's, so the file is good whatever is exported meanwhile.
    run(cook, name, [&] {
        return makeKeyed(cook, row, [&](const std::filesystem::path& path) {
            MeshAsset mesh;
            if (!AssetCook::readMesh(folder.cookedFile(plain->cooked), mesh) || !unwrapLightmap(mesh, name, watched)) return false;
            optimizeMeshForGpu(mesh);
            return put(cook, path, mesh, &AssetCook::writeMesh, &findMeshFault);
        });
    });

    // The rows need the mesh's files as they are now. An export that is saved and not cooked yet ends it here, and the next ask finds the charts.
    const std::string file = AssetName::fileOf(name);
    const std::optional<TableRow> now = rowOfSameMesh();
    if (ended || !now || folder.root() != cook.root) return false;
    row.inputs  = now->inputs;
    cook.inputs = row.inputs;
    cook.inputs.push_back(AssetName::settingsOf(file));
    cook.stamps = folder.stampsNow(cook.inputs);
    if (inputsKey(*now, cook.stamps) != now->read) return false;
    if (cook.complete) {
        run(cook, name, [&] {
            cookMesh(cook, row, ImportSettings::of(folder.resolve(file), false), [] { return MeshAsset{}; });
            return cook.complete;
        });
    }
    folder.addRows(std::move(cook.rows), cook.stamps);
    if (!cook.complete) giveUp(cook, AssetType::Mesh, name, LIGHTMAP_USE);
    return cook.complete;
}

std::optional<uint64_t> keyNow(AssetFolder& folder, const std::string& file) {
    const SingleAssetKind* single = singleAssetKindOf(file);
    if (!single) return std::nullopt;
    const TableRow row = singleRow(*single, file);
    FileCook cook{folder};
    stamp(cook, row.inputs);
    if (cook.stamps.empty()) return std::nullopt;
    return inputsKey(row, cook.stamps);
}

bool cookFolder(AssetFolder& folder) {
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(folder.assetsDir(), Walk::Tree);
    if (!files) return false;
    bool complete = true;
    for (const std::filesystem::path& path : *files) {
        if (Platform::stopRequested()) return false;
        const std::string file = nameOf(folder, path);
        if (cooksAlone(file) && !isCookCurrent(folder, file)) complete = cookFile(folder, file) && complete;
    }
    folder.saveChanges();
    if (complete) folder.removeUnnamedCooked();
    return complete;
}

} // namespace Vkm::Engine::Cook
