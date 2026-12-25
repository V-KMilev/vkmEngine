#define VKM_LOG_CATEGORY "IMPORT"

#include "import/model/ufbx_reader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>
#include <ufbx.h>

#include "vkm_log/logger.h"

#include "import/model/mesh_corners.h"
#include "resource/asset/skeleton_asset.h"

namespace Vkm::Engine::ModelReaders {

namespace {

using UfbxScene = std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)>;
using BakedAnim = std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)>;

std::string texturePath(const ufbx_texture& texture) {
    const ufbx_string& file = texture.relative_filename.length
        ? texture.relative_filename
        : texture.absolute_filename;
    std::string out(file.data, file.length);
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

// Pivots stay in the transforms of the nodes, so a joint is in the same place in every export of the character. The meshes are numbered in the order in which their nodes are visited, a parent before its children, and within a node in the order in which its materials are first used, as in the FBX SDK.
class UfbxReader {
    public:
        UfbxReader(const std::string& ref, const ufbx_scene* scene)
            : m_ref(ref)
            , m_scene(scene)
        {}
        ~UfbxReader() = default;

        UfbxReader(const UfbxReader& other) = delete;
        UfbxReader& operator=(const UfbxReader& other) = delete;

        UfbxReader(UfbxReader && other) = delete;
        UfbxReader& operator=(UfbxReader && other) = delete;

    public:
        SourceModel read() {
            m_nodeIndex.assign(m_scene->nodes.count, -1);
            readNodes();
            // After all nodes have an index, because a skin can use joints anywhere in the file.
            for (const auto& [index, node] : m_meshNodes) m_model.nodes[index].meshes = meshesOf(node);
            readClips();
            return std::move(m_model);
        }

    private:
        static std::string text(const ufbx_string& s) { return std::string(s.data, s.length); }

        static glm::vec3 vec3(const ufbx_vec3& v) {
            return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
        }
        static glm::quat quat(const ufbx_quat& q) {
            return glm::quat(
                static_cast<float>(q.w),
                static_cast<float>(q.x),
                static_cast<float>(q.y),
                static_cast<float>(q.z)
            );
        }
        static glm::mat4 mat4(const ufbx_matrix& m) {
            glm::mat4 out(1.0f);
            for (int c = 0; c < 4; ++c) {
                for (int r = 0; r < 3; ++r) out[c][r] = static_cast<float>(m.cols[c].v[r]);
            }
            return out;
        }

        // A node, then its first child with everything below it, then the next.
        void readNodes() {
            std::vector<std::pair<const ufbx_node*, int32_t>> left{{m_scene->root_node, -1}};
            while (!left.empty()) {
                const auto [node, parent] = left.back();
                left.pop_back();
                const int32_t index = addNode(node, parent);
                for (size_t c = node->children.count; c-- > 0;) left.push_back({node->children.data[c], index});
            }
        }

        int32_t addNode(const ufbx_node* node, int32_t parent) {
            const auto index = static_cast<uint32_t>(m_model.nodes.size());
            m_nodeIndex[node->typed_id] = static_cast<int32_t>(index);

            SourceNode out;
            out.name           = text(node->name);
            out.parent         = parent;
            out.local.position = vec3(node->local_transform.translation);
            out.local.rotation = quat(node->local_transform.rotation);
            out.local.scale    = vec3(node->local_transform.scale);
            m_model.nodes.push_back(std::move(out));
            if (parent >= 0) m_model.nodes[static_cast<size_t>(parent)].children.push_back(index);

            if (node->mesh) m_meshNodes.push_back({index, node});
            return static_cast<int32_t>(index);
        }

        std::vector<uint32_t> meshesOf(const ufbx_node* node) {
            const ufbx_mesh* mesh = node->mesh;
            const auto known = m_meshes.find(mesh);
            if (known != m_meshes.end()) return known->second;

            std::vector<uint32_t> out;
            for (size_t k = 0; k < mesh->material_part_usage_order.count; ++k) {
                const uint32_t partIndex   = mesh->material_part_usage_order.data[k];
                const ufbx_mesh_part& part = mesh->material_parts.data[partIndex];
                if (part.num_faces == 0) continue;
                const ufbx_material* material = part.index < node->materials.count
                    ? node->materials.data[part.index]
                    : nullptr;
                out.push_back(static_cast<uint32_t>(m_model.meshes.size()));
                const std::string label = meshLabel(m_ref, m_model.meshes.size());
                m_model.meshes.push_back(readPart(*mesh, part, materialIndex(material), label));
            }
            m_meshes.emplace(mesh, out);
            return out;
        }

        static const ufbx_skin_deformer* skinOf(const ufbx_mesh& mesh, const std::string& label) {
            if (mesh.skin_deformers.count == 0) return nullptr;
            if (mesh.skin_deformers.count > 1) {
                LOG_WARNING(
                    "%s: %zu skins; the first is imported",
                    label.c_str(),
                    static_cast<size_t>(mesh.skin_deformers.count)
                );
            }
            const ufbx_skin_deformer* skin = mesh.skin_deformers.data[0];
            if (skin->clusters.count > SkeletonAsset::MAX_BONES) {
                LOG_ERROR(
                    "%s: its skin names %zu joints, past the %u a rig may have; "
                    "imported unskinned",
                    label.c_str(),
                    static_cast<size_t>(skin->clusters.count),
                    SkeletonAsset::MAX_BONES
                );
                return nullptr;
            }
            return skin;
        }

        std::vector<SourceBone> readJoints(const ufbx_skin_deformer& skin) const {
            std::vector<SourceBone> bones;
            for (size_t c = 0; c < skin.clusters.count; ++c) {
                const ufbx_skin_cluster& cluster = *skin.clusters.data[c];
                const int32_t node = m_nodeIndex[cluster.bone_node->typed_id];
                bones.push_back({static_cast<uint32_t>(node), mat4(cluster.geometry_to_bone)});
            }
            return bones;
        }

        static Vertex readCorner(const ufbx_mesh& mesh, uint32_t index, bool tangents) {
            Vertex v;
            v.position = vec3(ufbx_get_vertex_vec3(&mesh.vertex_position, index));
            // Every mesh has normals, because ufbxOptions() lets ufbx make the missing ones.
            v.normal = vec3(ufbx_get_vertex_vec3(&mesh.vertex_normal, index));
            v.uv     = glm::vec2(0.0f);
            if (mesh.vertex_uv.exists) {
                const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh.vertex_uv, index);
                v.uv = glm::vec2(static_cast<float>(uv.x), static_cast<float>(uv.y));
            }
            v.tangent = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
            if (tangents) {
                const glm::vec3 t = vec3(ufbx_get_vertex_vec3(&mesh.vertex_tangent, index));
                const glm::vec3 b = vec3(ufbx_get_vertex_vec3(&mesh.vertex_bitangent, index));
                v.tangent = glm::vec4(t, glm::dot(glm::cross(v.normal, t), b) < 0.0f ? -1.0f : 1.0f);
            }
            return v;
        }

        static SkinVertex weightsOf(const ufbx_skin_deformer& skin, uint32_t vertex) {
            std::vector<VertexInfluence> influences;
            if (vertex < skin.vertices.count) {
                const ufbx_skin_vertex& weights = skin.vertices.data[vertex];
                for (uint32_t w = 0; w < weights.num_weights; ++w) {
                    const ufbx_skin_weight& weight = skin.weights.data[weights.weight_begin + w];
                    const auto bone = static_cast<uint16_t>(weight.cluster_index);
                    influences.push_back({bone, static_cast<float>(weight.weight)});
                }
            }
            return quantizeInfluences(influences);
        }

        SourceMesh readPart(
            const ufbx_mesh& mesh,
            const ufbx_mesh_part& part,
            uint32_t material,
            const std::string& label
        ) {
            SourceMesh out;
            out.material = material;
            const ufbx_skin_deformer* skin = skinOf(mesh, label);
            if (skin) out.bones = readJoints(*skin);
            if (mesh.vertex_color.exists) m_model.vertexColors = true;

            Corners corners;
            corners.hasUVs      = mesh.vertex_uv.exists;
            corners.hasTangents = mesh.vertex_tangent.exists && mesh.vertex_bitangent.exists;
            std::vector<uint32_t> triangle(mesh.max_face_triangles * 3);
            // Converted once for each point of the mesh, when a corner first uses it.
            std::vector<std::optional<SkinVertex>> pointSkin(skin ? mesh.num_vertices : 0);
            SkinReport report;
            for (size_t f = 0; f < part.face_indices.count; ++f) {
                const ufbx_face face     = mesh.faces.data[part.face_indices.data[f]];
                const uint32_t triangles = ufbx_triangulate_face(
                    triangle.data(),
                    triangle.size(),
                    &mesh,
                    face
                );
                for (uint32_t c = 0; c < triangles * 3; ++c) {
                    const uint32_t index = triangle[c];
                    corners.vertices.push_back(readCorner(mesh, index, corners.hasTangents));
                    if (!skin) continue;
                    std::optional<SkinVertex>& point = pointSkin[mesh.vertex_indices.data[index]];
                    if (!point) {
                        point = weightsOf(*skin, mesh.vertex_indices.data[index]);
                        if (point->weights[0] == 0) ++report.unweighted;
                    }
                    corners.skin.push_back(*point);
                }
            }
            logSkinReport(report, label);
            out.geometry = weldCorners(std::move(corners), label);
            return out;
        }

        uint32_t imageIndex(const ufbx_texture* texture) {
            if (texture->type != UFBX_TEXTURE_FILE && texture->file_textures.count) {
                texture = texture->file_textures.data[0];
            }
            const auto known = m_images.find(texture);
            if (known != m_images.end()) return known->second;

            SourceImage out;
            if (texture->content.size) {
                const auto* bytes = static_cast<const unsigned char*>(texture->content.data);
                out.embedded.assign(bytes, bytes + texture->content.size);
                out.ref = "*" + std::to_string(texture->typed_id);
            } else {
                out.ref = texturePath(*texture);
            }
            const auto index = static_cast<uint32_t>(m_model.images.size());
            m_model.images.push_back(std::move(out));
            m_images.emplace(texture, index);
            return index;
        }

        void addMap(
            SourceMaterial& material,
            const ufbx_texture* texture,
            MaterialMapMember slot,
            TextureUsage usage
        ) {
            if (texture) material.maps.push_back({slot, usage, imageIndex(texture)});
        }

        uint32_t materialIndex(const ufbx_material* material) {
            const auto known = m_materials.find(material);
            if (known != m_materials.end()) return known->second;

            SourceMaterial out;
            if (material) {
                MaterialAsset& v = out.values;
                const ufbx_material_pbr_maps& pbr = material->pbr;
                // A value that the file does not give keeps the engine's default, and not the one that ufbx fills in.
                const auto stated = [](const ufbx_material_map& map, float fallback) {
                    return map.has_value ? static_cast<float>(map.value_real) : fallback;
                };
                v.albedo = glm::vec4(
                    vec3(pbr.base_color.value_vec3) * static_cast<float>(pbr.base_factor.value_real),
                    stated(pbr.opacity, 1.0f)
                );
                v.emission  = vec3(pbr.emission_color.value_vec3)
                    * static_cast<float>(pbr.emission_factor.value_real);
                v.metallic  = stated(pbr.metalness, v.metallic);
                v.roughness = stated(pbr.roughness, v.roughness);
                v.type      = isSeenThrough(v.albedo.w) ? MaterialType::Transparent : MaterialType::Opaque;

                const ufbx_texture* normalMap = pbr.normal_map.texture
                    ? pbr.normal_map.texture
                    : material->fbx.bump.texture;

                addMap(out, pbr.base_color.texture, &MaterialAsset::albedoTexture, TextureUsage::Color);
                addMap(out, normalMap, &MaterialAsset::normalTexture, TextureUsage::Normal);
                addMap(out, pbr.emission_color.texture, &MaterialAsset::emissionTexture, TextureUsage::Color);
                addMap(out, pbr.ambient_occlusion.texture, &MaterialAsset::aoTexture, TextureUsage::Data);
                addMap(out, pbr.metalness.texture, &MaterialAsset::metallicTexture, TextureUsage::Data);
                addMap(out, pbr.roughness.texture, &MaterialAsset::roughnessTexture, TextureUsage::Data);
            }
            const auto index = static_cast<uint32_t>(m_model.materials.size());
            m_model.materials.push_back(std::move(out));
            m_materials.emplace(material, index);
            if (!material) m_model.standIn = static_cast<int32_t>(index);
            return index;
        }

        static SourceChannel channelOf(const ufbx_baked_node& node, uint32_t index) {
            SourceChannel channel;
            channel.node = index;
            for (const ufbx_baked_vec3& key : node.translation_keys) {
                channel.positionTimes.push_back(static_cast<float>(key.time));
                channel.positions.push_back(vec3(key.value));
            }
            for (const ufbx_baked_quat& key : node.rotation_keys) {
                channel.rotationTimes.push_back(static_cast<float>(key.time));
                channel.rotations.push_back(quat(key.value));
            }
            for (const ufbx_baked_vec3& key : node.scale_keys) {
                channel.scaleTimes.push_back(static_cast<float>(key.time));
                channel.scales.push_back(vec3(key.value));
            }
            return channel;
        }

        SourceClip readClip(const ufbx_anim_stack& stack) const {
            ufbx_bake_opts options{};
            options.trim_start_time = true;
            ufbx_error error{};
            const BakedAnim baked(
                ufbx_bake_anim(m_scene, stack.anim, &options, &error),
                &ufbx_free_baked_anim
            );
            SourceClip clip;
            if (!baked) {
                char message[256];
                ufbx_format_error(message, sizeof(message), &error);
                LOG_ERROR(
                    "Model '%s': take '%s' did not bake: %s",
                    m_ref.c_str(),
                    text(stack.name).c_str(),
                    message
                );
                return clip;
            }
            clip.duration = static_cast<float>(baked->playback_duration);
            for (const ufbx_baked_node& node : baked->nodes) {
                const int32_t index = m_nodeIndex[node.typed_id];
                if (index >= 0) clip.channels.push_back(channelOf(node, static_cast<uint32_t>(index)));
            }
            return clip;
        }

        // An empty animation, such as "Take 001", is not a clip. Counting it would change the numbers of the others.
        void readClips() {
            for (const ufbx_anim_stack* stack : m_scene->anim_stacks) {
                size_t animated = 0;
                for (const ufbx_anim_layer* layer : stack->layers) animated += layer->anim_props.count;
                if (animated > 0) m_model.clips.push_back(readClip(*stack));
            }
        }

    private:
        std::string       m_ref;
        const ufbx_scene* m_scene = nullptr;
        SourceModel       m_model;

        std::vector<int32_t>                                        m_nodeIndex;  ///< The index in SourceModel::nodes of each ufbx node.
        std::unordered_map<const ufbx_mesh*, std::vector<uint32_t>> m_meshes;
        std::unordered_map<const ufbx_material*, uint32_t>          m_materials;
        std::unordered_map<const ufbx_texture*, uint32_t>           m_images;
        std::vector<std::pair<uint32_t, const ufbx_node*>>          m_meshNodes;
};

// In one place, so that listing the files and parsing them open the same ones.
ufbx_load_opts ufbxOptions() {
    ufbx_load_opts options{};
    options.target_axes                   = ufbx_axes_right_handed_y_up;
    options.target_unit_meters            = 1.0f;
    options.space_conversion              = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    options.geometry_transform_handling   = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
    options.inherit_mode_handling         = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
    options.pivot_handling                = UFBX_PIVOT_HANDLING_RETAIN;
    options.generate_missing_normals      = true;
    options.clean_skin_weights            = true;
    options.load_external_files           = true;
    options.ignore_missing_external_files = true;
    options.obj_search_mtl_by_filename    = true;
    return options;
}

template<typename Note>
bool noteAndOpen(
    void* user,
    ufbx_stream* stream,
    const char* path,
    size_t length,
    const ufbx_open_file_info* info
) {
    // When ufbx tries a path on its own, such as a .mtl with the name of the OBJ, the original name is the path itself. For a file that the model names, it is the name as written there.
    const std::string_view asked(path, length);
    const ufbx_blob& original = info->original_filename;
    const std::string_view named(static_cast<const char*>(original.data), original.size);
    (*static_cast<Note*>(user))(std::filesystem::path(std::string(asked)), named != asked);
    return ufbx_open_file(stream, path, length, nullptr, nullptr);
}

} // namespace

std::vector<std::filesystem::path> filesNamedByUfbx(const std::filesystem::path& path, ModelFiles which) {
    std::vector<std::filesystem::path> files;
    // See filesNamedBy().
    auto note = [&](const std::filesystem::path& file, bool named) {
        std::error_code ec;
        if (named || std::filesystem::exists(file, ec)) files.push_back(file);
    };

    // The images inside the file are loaded only for the list of images, to tell them from the ones in files.
    ufbx_load_opts options = ufbxOptions();
    options.ignore_geometry   = true;
    options.ignore_animation  = true;
    options.ignore_embedded   = which == ModelFiles::Read;
    options.open_file_cb.user = &note;
    options.open_file_cb.fn   = &noteAndOpen<decltype(note)>;
    const UfbxScene scene(ufbx_load_file(path.string().c_str(), &options, nullptr), &ufbx_free_scene);
    if (!scene || which != ModelFiles::AndImages) return files;
    for (const ufbx_texture* texture : scene->textures) {
        const std::string file = texturePath(*texture);
        if (texture->type != UFBX_TEXTURE_FILE || texture->content.size || file.empty()) continue;
        const std::filesystem::path named(file);
        files.push_back(named.is_absolute() ? named : path.parent_path() / named);
    }
    return files;
}

std::unique_ptr<SourceModel> parseUfbx(const std::string& path, const std::string& ref) {
    const ufbx_load_opts options = ufbxOptions();
    ufbx_error error{};
    const UfbxScene scene(ufbx_load_file(path.c_str(), &options, &error), &ufbx_free_scene);
    if (!scene) {
        char message[512];
        ufbx_format_error(message, sizeof(message), &error);
        LOG_ERROR("Model load failed '%s': %s", ref.c_str(), message);
        return nullptr;
    }
    UfbxReader reader(ref, scene.get());
    return std::make_unique<SourceModel>(reader.read());
}

} // namespace Vkm::Engine::ModelReaders
