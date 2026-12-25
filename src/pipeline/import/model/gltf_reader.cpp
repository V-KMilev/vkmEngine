#define VKM_LOG_CATEGORY "IMPORT"

#include "import/model/gltf_reader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>

#include "vkm_log/logger.h"

#include "base/utf8.h"
#include "import/model/mesh_corners.h"
#include "resource/asset/skeleton_asset.h"

namespace Vkm::Engine::ModelReaders {

namespace {

using GltfData = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;

std::string fileOfUri(const char* uri) {
    if (!uri || !*uri || std::strncmp(uri, "data:", 5) == 0) return {};
    std::string file = uri;
    file.resize(cgltf_decode_uri(file.data()));
    return file;
}

std::vector<unsigned char> decodeDataUri(const char* uri) {
    const char* comma = std::strchr(uri, ',');
    if (!comma || !std::strstr(uri, ";base64")) return {};
    const std::string payload = comma + 1;
    size_t size = payload.size() / 4 * 3;
    for (auto it = payload.rbegin(); it != payload.rend() && *it == '='; ++it) --size;
    cgltf_options options{};
    void* decoded = nullptr;
    const cgltf_result result = cgltf_load_buffer_base64(&options, size, payload.c_str(), &decoded);
    if (result != cgltf_result_success) return {};
    const auto* bytes = static_cast<const unsigned char*>(decoded);
    std::vector<unsigned char> out(bytes, bytes + size);
    std::free(decoded);
    return out;
}

Transform localOf(const cgltf_node& node) {
    if (node.has_matrix) return Transform::fromModelMatrix(glm::make_mat4(node.matrix));
    Transform local;
    if (node.has_translation) local.position = glm::make_vec3(node.translation);
    if (node.has_rotation) {
        local.rotation = glm::quat(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
    }
    if (node.has_scale) local.scale = glm::make_vec3(node.scale);
    return local;
}

struct Attributes {
    const cgltf_accessor* positions = nullptr;
    const cgltf_accessor* normals   = nullptr;
    const cgltf_accessor* uvs       = nullptr;  ///< Only the first set. A material reads every map at the same UVs.
    const cgltf_accessor* tangents  = nullptr;
    bool                  colors    = false;    ///< Whether there are any.

    std::vector<std::pair<const cgltf_accessor*, const cgltf_accessor*>> influenceSets;  ///< The joints and the weights of each set, in the order of the sets.
};

Attributes attributesOf(const cgltf_primitive& primitive) {
    Attributes attributes;
    std::map<cgltf_int, const cgltf_accessor*> joints;
    std::map<cgltf_int, const cgltf_accessor*> weights;
    for (cgltf_size a = 0; a < primitive.attributes_count; ++a) {
        const cgltf_attribute& attribute = primitive.attributes[a];
        switch (attribute.type) {
            case cgltf_attribute_type_position: attributes.positions = attribute.data; break;
            case cgltf_attribute_type_normal:   attributes.normals   = attribute.data; break;
            case cgltf_attribute_type_tangent:  attributes.tangents  = attribute.data; break;
            case cgltf_attribute_type_texcoord:
                if (attribute.index == 0) attributes.uvs = attribute.data;
                break;
            case cgltf_attribute_type_joints:  joints[attribute.index]  = attribute.data; break;
            case cgltf_attribute_type_weights: weights[attribute.index] = attribute.data; break;
            case cgltf_attribute_type_color:   attributes.colors = true; break;
            default: break;
        }
    }
    for (const auto& [set, accessor] : joints) {
        const auto weighted = weights.find(set);
        if (weighted != weights.end()) attributes.influenceSets.push_back({accessor, weighted->second});
    }
    // glTF asks for flat faces and new tangents where a mesh has no normals.
    if (!attributes.normals) attributes.tangents = nullptr;
    return attributes;
}

std::vector<Vertex> readVertices(const Attributes& attributes) {
    // cgltf_validate has checked that every attribute has this many entries, and that every index is below it.
    std::vector<Vertex> vertices(attributes.positions->count);
    for (size_t i = 0; i < vertices.size(); ++i) {
        Vertex& v = vertices[i];
        cgltf_accessor_read_float(attributes.positions, i, glm::value_ptr(v.position), 3);
        v.normal = glm::vec3(0.0f);
        if (attributes.normals) cgltf_accessor_read_float(attributes.normals, i, glm::value_ptr(v.normal), 3);
        v.uv = glm::vec2(0.0f);
        if (attributes.uvs) {
            cgltf_accessor_read_float(attributes.uvs, i, glm::value_ptr(v.uv), 2);
            v.uv.y = 1.0f - v.uv.y;
        }
        v.tangent = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
        if (attributes.tangents) {
            cgltf_accessor_read_float(attributes.tangents, i, glm::value_ptr(v.tangent), 4);
            v.tangent.w = v.tangent.w < 0.0f ? -1.0f : 1.0f;
        }
    }
    return vertices;
}

std::vector<SkinVertex> readWeights(const Attributes& attributes, size_t joints, const std::string& label) {
    std::vector<SkinVertex>      skin(attributes.positions->count);
    std::vector<VertexInfluence> influences;
    SkinReport                   report;
    for (size_t i = 0; i < skin.size(); ++i) {
        influences.clear();
        for (const auto& [jointAccessor, weightAccessor] : attributes.influenceSets) {
            cgltf_uint joint[4] = {0, 0, 0, 0};
            float weight[4]     = {0.0f, 0.0f, 0.0f, 0.0f};
            cgltf_accessor_read_uint(jointAccessor, i, joint, 4);
            cgltf_accessor_read_float(weightAccessor, i, weight, 4);
            for (int k = 0; k < 4; ++k) {
                if (!(weight[k] > 0.0f)) continue;
                if (joint[k] >= joints) {
                    ++report.outOfRange;
                    continue;
                }
                influences.push_back({static_cast<uint16_t>(joint[k]), weight[k]});
            }
        }
        skin[i] = quantizeInfluences(influences);
        if (skin[i].weights[0] == 0) ++report.unweighted;
    }
    logSkinReport(report, label);
    return skin;
}

std::vector<uint32_t> triangleIndices(const cgltf_primitive& primitive, size_t vertexCount) {
    std::vector<uint32_t> list;
    const size_t count = primitive.indices ? primitive.indices->count : vertexCount;
    list.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t index = primitive.indices
            ? static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, i))
            : static_cast<uint32_t>(i);
        list.push_back(index);
    }
    std::vector<uint32_t> out;
    switch (primitive.type) {
        case cgltf_primitive_type_triangles:
            out = std::move(list);
            out.resize(out.size() / 3 * 3);
            break;
        case cgltf_primitive_type_triangle_strip:
            for (size_t i = 2; i < list.size(); ++i) {
                const bool even = (i % 2) == 0;
                out.insert(
                    out.end(),
                    {list[i - 2], even ? list[i - 1] : list[i], even ? list[i] : list[i - 1]}
                );
            }
            break;
        case cgltf_primitive_type_triangle_fan:
            for (size_t i = 2; i < list.size(); ++i) out.insert(out.end(), {list[0], list[i - 1], list[i]});
            break;
        default:
            break;
    }
    return out;
}

Corners cornersOf(
    const cgltf_primitive& primitive,
    const Attributes& attributes,
    const std::vector<Vertex>& vertices,
    const std::vector<SkinVertex>& skin
) {
    Corners corners;
    corners.hasUVs      = attributes.uvs != nullptr;
    corners.hasTangents = attributes.tangents != nullptr;
    const std::vector<uint32_t> triangles = triangleIndices(primitive, vertices.size());
    corners.vertices.reserve(triangles.size());
    if (!skin.empty()) corners.skin.reserve(triangles.size());
    for (const uint32_t index : triangles) {
        corners.vertices.push_back(vertices[index]);
        if (!skin.empty()) corners.skin.push_back(skin[index]);
    }
    return corners;
}

glm::vec3 vec3From(const float* f) {
    return glm::make_vec3(f);
}

glm::quat quatFrom(const float* f) {
    return glm::normalize(glm::quat(f[3], f[0], f[1], f[2]));
}

// A glTF is already right-handed and in meters with +Y up, so only V is turned around.
class GltfReader {
    public:
        GltfReader(const std::string& ref, const cgltf_data* data)
            : m_ref(ref)
            , m_data(data)
        {}
        ~GltfReader() = default;

        GltfReader(const GltfReader& other) = delete;
        GltfReader& operator=(const GltfReader& other) = delete;

        GltfReader(GltfReader && other) = delete;
        GltfReader& operator=(GltfReader && other) = delete;

    public:
        std::unique_ptr<SourceModel> read() {
            readImages();
            readMaterials();
            readNodes();
            readMeshes();
            readClips();
            return std::make_unique<SourceModel>(std::move(m_model));
        }

    private:
        void readImages() {
            for (cgltf_size i = 0; i < m_data->images_count; ++i) {
                const cgltf_image& image = m_data->images[i];
                SourceImage out;
                if (image.buffer_view) {
                    // When cgltf did not load the buffer, because it is compressed, the image counts as missing.
                    const cgltf_buffer_view& view = *image.buffer_view;
                    if (view.buffer->data) {
                        const auto* bytes = static_cast<const unsigned char*>(view.buffer->data);
                        out.embedded.assign(bytes + view.offset, bytes + view.offset + view.size);
                    }
                } else if (const std::string file = fileOfUri(image.uri); !file.empty()) {
                    out.ref = Utf8::mended(file);
                    if (out.ref != file) {
                        LOG_WARNING(
                            "%s: it names the image '%s', which is not UTF-8, so no asset can be; rename "
                            "that file and name it so in the model",
                            m_ref.c_str(),
                            out.ref.c_str()
                        );
                    }
                } else if (image.uri) {
                    out.embedded = decodeDataUri(image.uri);
                }
                if (out.ref.empty()) out.ref = "*" + std::to_string(i);
                m_model.images.push_back(std::move(out));
            }
            for (cgltf_size i = 0; i < m_data->textures_count; ++i) {
                const cgltf_texture& texture = m_data->textures[i];
                if (!texture.image || !texture.sampler) continue;
                if (texture.sampler->mag_filter != cgltf_filter_type_nearest) continue;
                m_model.images[cgltf_image_index(m_data, texture.image)].sharp = true;
            }
        }

        void addMap(
            SourceMaterial& material,
            const cgltf_texture_view& view,
            MaterialMapMember slot,
            TextureUsage usage
        ) const {
            if (!view.texture || !view.texture->image) return;
            const auto image = static_cast<uint32_t>(cgltf_image_index(m_data, view.texture->image));
            material.maps.push_back({slot, usage, image});
        }

        void readCore(const cgltf_material& material, SourceMaterial& out) const {
            MaterialAsset& v = out.values;
            const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
            v.albedo      = glm::make_vec4(pbr.base_color_factor);
            v.metallic    = pbr.metallic_factor;
            v.roughness   = pbr.roughness_factor;
            v.emission    = glm::make_vec3(material.emissive_factor);
            v.doubleSided = material.double_sided != 0;
            addMap(out, pbr.base_color_texture, &MaterialAsset::albedoTexture, TextureUsage::Color);
            addMap(out, pbr.metallic_roughness_texture, &MaterialAsset::metallicRoughnessTexture, TextureUsage::Data);
            addMap(out, material.normal_texture, &MaterialAsset::normalTexture, TextureUsage::Normal);
            addMap(out, material.occlusion_texture, &MaterialAsset::aoTexture, TextureUsage::Data);
            addMap(out, material.emissive_texture, &MaterialAsset::emissionTexture, TextureUsage::Color);
            if (material.normal_texture.texture) v.normalScale = material.normal_texture.scale;
        }

        // The engine's material reads every map at the same UVs, so it uses the texture transform of the base color, or of the normal map when there is no base color. The offset is converted for the mesh's V, which was turned around.
        void readTextureTransform(const cgltf_material& material, MaterialAsset& v) const {
            const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
            const cgltf_texture_view& base = pbr.base_color_texture.texture
                ? pbr.base_color_texture
                : material.normal_texture;
            if (base.has_transform) {
                v.uvScale  = glm::make_vec2(base.transform.scale);
                v.uvOffset = {base.transform.offset[0], 1.0f - v.uvScale.y - base.transform.offset[1]};
            }
            const auto applied = [](const cgltf_texture_view& view) {
                cgltf_texture_transform identity{};
                identity.scale[0] = 1.0f;
                identity.scale[1] = 1.0f;
                return view.has_transform ? view.transform : identity;
            };
            const cgltf_texture_transform common = applied(base);
            const auto differs = [&](const cgltf_texture_view* view) {
                if (!view->texture) return false;
                const cgltf_texture_transform own = applied(*view);
                const cgltf_int set = own.has_texcoord ? own.texcoord : view->texcoord;
                return set != 0 || own.rotation != 0.0f
                    || own.scale[0] != common.scale[0] || own.scale[1] != common.scale[1]
                    || own.offset[0] != common.offset[0] || own.offset[1] != common.offset[1];
            };
            const cgltf_texture_view* views[] = {
                &pbr.base_color_texture,
                &pbr.metallic_roughness_texture,
                &material.normal_texture,
                &material.occlusion_texture,
                &material.emissive_texture
            };
            if (std::any_of(std::begin(views), std::end(views), differs)) {
                LOG_WARNING(
                    "Model '%s': %s has a map on a second UV set, or one whose texture transform rotates or "
                    "is not the base color's. Each map is read at the first set, with the base color's transform",
                    m_ref.c_str(),
                    material.name ? material.name : "a material"
                );
            }
        }

        void readExtensions(const cgltf_material& material, SourceMaterial& out) const {
            MaterialAsset& v = out.values;
            if (material.has_emissive_strength) {
                v.emissiveStrength = material.emissive_strength.emissive_strength;
            }
            if (material.has_ior && material.ior.ior > 0.0f) v.ior = material.ior.ior;
            if (material.has_transmission) {
                v.transmission = material.transmission.transmission_factor;
                addMap(
                    out,
                    material.transmission.transmission_texture,
                    &MaterialAsset::transmissionTexture,
                    TextureUsage::Data
                );
            }
            // A thickness of zero means a thin wall. An infinite attenuation distance stays at the default, so that the field can be edited.
            if (material.has_volume) {
                v.thicknessFactor  = material.volume.thickness_factor;
                v.attenuationColor = glm::make_vec3(material.volume.attenuation_color);
                const float distance = material.volume.attenuation_distance;
                if (distance > 0.0f && distance < std::numeric_limits<float>::max()) {
                    v.attenuationDistance = distance;
                }
            }
            if (material.has_clearcoat) {
                v.clearcoat          = material.clearcoat.clearcoat_factor;
                v.clearcoatRoughness = material.clearcoat.clearcoat_roughness_factor;
                addMap(
                    out,
                    material.clearcoat.clearcoat_texture,
                    &MaterialAsset::clearcoatTexture,
                    TextureUsage::Data
                );
            }
            if (material.has_sheen) {
                const cgltf_sheen& sheen = material.sheen;
                v.sheenColor     = glm::make_vec3(sheen.sheen_color_factor);
                v.sheenRoughness = sheen.sheen_roughness_factor;
                if (sheen.sheen_color_texture.texture || sheen.sheen_roughness_texture.texture) {
                    LOG_WARNING(
                        "%s: its sheen textures are not imported, its sheen factors are",
                        material.name ? material.name : "a material"
                    );
                }
            }
        }

        // glTF ignores the alpha of an OPAQUE material. Glass with transmission has an alpha of 1, so its transmission makes it Transparent.
        static void readAlphaMode(const cgltf_material& material, MaterialAsset& v) {
            switch (material.alpha_mode) {
                case cgltf_alpha_mode_mask:
                    v.type        = MaterialType::AlphaMask;
                    v.alphaCutoff = material.alpha_cutoff;
                    break;
                case cgltf_alpha_mode_blend:
                    v.type = MaterialType::Transparent;
                    break;
                case cgltf_alpha_mode_opaque:
                case cgltf_alpha_mode_max_enum:
                    v.type = isSeenThrough(1.0f - v.transmission) ? MaterialType::Transparent : MaterialType::Opaque;
                    break;
            }
        }

        // Null gives the default material, whose values are those that cgltf sets for a material that does not state them.
        SourceMaterial readMaterial(const cgltf_material* material) const {
            SourceMaterial out;
            out.values.metallic  = 1.0f;
            out.values.roughness = 1.0f;
            if (!material) return out;
            readCore(*material, out);
            readTextureTransform(*material, out.values);
            readExtensions(*material, out);
            readAlphaMode(*material, out.values);
            return out;
        }

        void readMaterials() {
            for (cgltf_size i = 0; i < m_data->materials_count; ++i) {
                m_model.materials.push_back(readMaterial(&m_data->materials[i]));
            }
        }

        uint32_t standInMaterial() {
            if (m_model.standIn < 0) {
                m_model.standIn = static_cast<int32_t>(m_model.materials.size());
                m_model.materials.push_back(readMaterial(nullptr));
            }
            return static_cast<uint32_t>(m_model.standIn);
        }

        // A node, then its first child with everything below it, then the next.
        void readNodes() {
            m_nodeIndex.assign(m_data->nodes_count, -1);
            m_model.nodes.push_back(SourceNode{});
            const cgltf_scene* first = m_data->scenes_count ? &m_data->scenes[0] : nullptr;
            const cgltf_scene* scene = m_data->scene ? m_data->scene : first;
            std::vector<std::pair<const cgltf_node*, uint32_t>> left;  // Each with its parent's index. The last is next.
            if (scene) {
                for (cgltf_size i = scene->nodes_count; i-- > 0;) left.push_back({scene->nodes[i], 0});
            } else {
                for (cgltf_size i = m_data->nodes_count; i-- > 0;) {
                    if (!m_data->nodes[i].parent) left.push_back({&m_data->nodes[i], 0});
                }
            }
            while (!left.empty()) {
                const auto [node, parent] = left.back();
                left.pop_back();
                // The file can reach a node in two ways.
                if (m_nodeIndex[static_cast<size_t>(cgltf_node_index(m_data, node))] >= 0) continue;
                const uint32_t index = addNode(node, parent);
                for (cgltf_size c = node->children_count; c-- > 0;) left.push_back({node->children[c], index});
            }
        }

        uint32_t addNode(const cgltf_node* node, uint32_t parent) {
            const auto nodeIndex = static_cast<size_t>(cgltf_node_index(m_data, node));
            const auto index     = static_cast<uint32_t>(m_model.nodes.size());
            m_nodeIndex[nodeIndex] = static_cast<int32_t>(index);

            SourceNode out;
            out.name = node->name ? Utf8::mended(node->name) : std::string{};
            if (out.name.empty()) out.name = "node" + std::to_string(nodeIndex);
            out.parent = static_cast<int32_t>(parent);
            out.local  = localOf(*node);
            m_model.nodes.push_back(std::move(out));
            m_model.nodes[parent].children.push_back(index);

            // In glTF the skin belongs to the node. When two nodes with skins share a mesh, the mesh gets the skin of the first one.
            if (node->mesh && node->skin) m_skinOf.emplace(node->mesh, node->skin);
            if (node->mesh) m_meshNodes.push_back({index, node->mesh});
            return index;
        }

        void readMeshes() {
            std::unordered_map<const cgltf_mesh*, uint32_t> first;
            for (cgltf_size m = 0; m < m_data->meshes_count; ++m) {
                const cgltf_mesh& mesh = m_data->meshes[m];
                first[&mesh] = static_cast<uint32_t>(m_model.meshes.size());
                const auto skinned     = m_skinOf.find(&mesh);
                const cgltf_skin* skin = skinned != m_skinOf.end() ? skinned->second : nullptr;
                for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
                    const std::string label = meshLabel(m_ref, m_model.meshes.size());
                    m_model.meshes.push_back(readPrimitive(mesh.primitives[p], skin, label));
                }
            }
            for (const auto& [node, mesh] : m_meshNodes) {
                for (cgltf_size p = 0; p < mesh->primitives_count; ++p) {
                    m_model.nodes[node].meshes.push_back(first[mesh] + static_cast<uint32_t>(p));
                }
            }
        }

        std::vector<SourceBone> readJoints(const cgltf_skin& skin, const std::string& label) const {
            if (skin.joints_count > SkeletonAsset::MAX_BONES) {
                LOG_ERROR(
                    "%s: its skin names %zu joints, past the %u a rig may have; "
                    "imported unskinned",
                    label.c_str(),
                    static_cast<size_t>(skin.joints_count),
                    SkeletonAsset::MAX_BONES
                );
                return {};
            }
            std::vector<SourceBone> bones;
            for (cgltf_size j = 0; j < skin.joints_count; ++j) {
                const auto node = static_cast<size_t>(cgltf_node_index(m_data, skin.joints[j]));
                if (m_nodeIndex[node] < 0) {
                    LOG_ERROR(
                        "%s: its skin names joint '%s', which is in no scene the file shows; "
                        "imported unskinned",
                        label.c_str(),
                        skin.joints[j]->name ? skin.joints[j]->name : ""
                    );
                    return {};
                }
                SourceBone bone;
                bone.node = static_cast<uint32_t>(m_nodeIndex[node]);
                if (skin.inverse_bind_matrices) {
                    cgltf_accessor_read_float(
                        skin.inverse_bind_matrices,
                        j,
                        glm::value_ptr(bone.inverseBind),
                        16
                    );
                }
                bones.push_back(bone);
            }
            return bones;
        }

        SourceMesh readPrimitive(
            const cgltf_primitive& primitive,
            const cgltf_skin* skin,
            const std::string& label
        ) {
            SourceMesh out;
            out.material = primitive.material
                ? static_cast<uint32_t>(cgltf_material_index(m_data, primitive.material))
                : standInMaterial();
            const Attributes attributes = attributesOf(primitive);
            if (attributes.colors) m_model.vertexColors = true;
            if (!attributes.positions) return out;

            const std::vector<Vertex> vertices = readVertices(attributes);
            std::vector<SkinVertex>   weights;
            if (skin && !attributes.influenceSets.empty()) {
                out.bones = readJoints(*skin, label);
                if (!out.bones.empty()) weights = readWeights(attributes, out.bones.size(), label);
            }
            out.geometry = weldCorners(cornersOf(primitive, attributes, vertices, weights), label);
            return out;
        }

        template<typename T, size_t N>
        void readKeys(
            const cgltf_animation_sampler& sampler,
            std::vector<float>& times,
            std::vector<T>& values,
            T (*make)(const float*)
        ) {
            const cgltf_accessor* input  = sampler.input;
            const cgltf_accessor* output = sampler.output;
            // cgltf_validate has checked that there is one output value for each time, or three for a cubic spline.
            const size_t stride = sampler.interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;

            for (size_t k = 0; k < input->count; ++k) {
                float time     = 0.0f;
                float value[N] = {};
                cgltf_accessor_read_float(input, k, &time, 1);
                cgltf_accessor_read_float(output, k * stride + (stride == 3 ? 1 : 0), value, N);
                times.push_back(time);
                values.push_back(make(value));
                if (sampler.interpolation == cgltf_interpolation_type_step && k + 1 < input->count) {
                    float next = 0.0f;
                    cgltf_accessor_read_float(input, k + 1, &next, 1);
                    times.push_back(std::nextafter(next, time));
                    values.push_back(make(value));
                }
            }
            if (stride == 3 && !m_warnedCubic) {
                LOG_WARNING(
                    "Model '%s': a CUBICSPLINE channel is sampled at its keys and interpolated "
                    "linearly between them",
                    m_ref.c_str()
                );
                m_warnedCubic = true;
            }
        }

        void readChannel(const cgltf_animation_channel& channel, SourceChannel& target) {
            const cgltf_animation_sampler& sampler = *channel.sampler;
            switch (channel.target_path) {
                case cgltf_animation_path_type_translation:
                    readKeys<glm::vec3, 3>(sampler, target.positionTimes, target.positions, &vec3From);
                    break;
                case cgltf_animation_path_type_rotation:
                    readKeys<glm::quat, 4>(sampler, target.rotationTimes, target.rotations, &quatFrom);
                    break;
                case cgltf_animation_path_type_scale:
                    readKeys<glm::vec3, 3>(sampler, target.scaleTimes, target.scales, &vec3From);
                    break;
                default:
                    break;
            }
        }

        SourceClip readClip(const cgltf_animation& animation) {
            SourceClip clip;
            std::unordered_map<uint32_t, size_t> channelOf;
            for (cgltf_size c = 0; c < animation.channels_count; ++c) {
                const cgltf_animation_channel& channel = animation.channels[c];
                if (!channel.target_node) continue;
                const int32_t node = m_nodeIndex[cgltf_node_index(m_data, channel.target_node)];
                if (node < 0) continue;
                auto [it, added] = channelOf.emplace(static_cast<uint32_t>(node), clip.channels.size());
                if (added) {
                    clip.channels.push_back(SourceChannel{});
                    clip.channels.back().node = static_cast<uint32_t>(node);
                }
                readChannel(channel, clip.channels[it->second]);
            }
            for (const SourceChannel& channel : clip.channels) {
                const std::vector<float>* paths[] = {
                    &channel.positionTimes,
                    &channel.rotationTimes,
                    &channel.scaleTimes
                };
                for (const std::vector<float>* times : paths) {
                    if (!times->empty()) clip.duration = std::max(clip.duration, times->back());
                }
            }
            return clip;
        }

        void readClips() {
            for (cgltf_size a = 0; a < m_data->animations_count; ++a) {
                m_model.clips.push_back(readClip(m_data->animations[a]));
            }
        }

    private:
        std::string       m_ref;
        const cgltf_data* m_data = nullptr;
        SourceModel       m_model;

        std::vector<int32_t>                                     m_nodeIndex;  ///< The index in SourceModel::nodes of each cgltf node; -1 for one that is in no scene.
        std::unordered_map<const cgltf_mesh*, const cgltf_skin*> m_skinOf;
        std::vector<std::pair<uint32_t, const cgltf_mesh*>>      m_meshNodes;
        bool                                                     m_warnedCubic = false;
};

const char* reasonOf(cgltf_result result) {
    switch (result) {
        case cgltf_result_data_too_short:   return "the file is shorter than its header says";
        case cgltf_result_unknown_format:   return "not a glTF file";
        case cgltf_result_invalid_json:     return "the JSON does not parse";
        case cgltf_result_invalid_gltf:     return "the JSON is not valid glTF";
        case cgltf_result_file_not_found:   return "a file it names was not found";
        case cgltf_result_io_error:         return "a read failed";
        case cgltf_result_out_of_memory:    return "out of memory";
        case cgltf_result_legacy_gltf:      return "glTF 1.0, which is not supported";
        default:                            return "cgltf refused it";
    }
}

// Call it before cgltf_validate, whose products can overflow.
bool countsLieInTheirBytes(const cgltf_data& data) {
    // This sum cannot overflow, because cgltf reads the sizes as signed numbers.
    for (cgltf_size v = 0; v < data.buffer_views_count; ++v) {
        const cgltf_buffer_view& view = data.buffer_views[v];
        if (view.offset + view.size > view.buffer->size) return false;
    }
    // cgltf_validate refuses an element of size zero.
    const auto fits = [](cgltf_size count, cgltf_size elementSize, const cgltf_buffer_view* view) {
        return !view || count == 0 || elementSize == 0 || count - 1 <= view->size / elementSize;
    };
    for (cgltf_size a = 0; a < data.accessors_count; ++a) {
        const cgltf_accessor& accessor = data.accessors[a];
        if (!fits(accessor.count, accessor.stride, accessor.buffer_view)) return false;
        if (!accessor.is_sparse) continue;
        const cgltf_accessor_sparse& sparse = accessor.sparse;
        const cgltf_size indexSize = cgltf_component_size(sparse.indices_component_type);
        if (!fits(sparse.count, indexSize, sparse.indices_buffer_view)) return false;
    }
    return true;
}

// Find data that cgltf returns as zeros, such as sparse or compressed accessors, which would be cooked as if they were the model. Morph targets are not read, so they are not checked.
std::string unreadableReason(const cgltf_data& data) {
    // cgltf converts the integers of the first one to floats, and readTextureTransform() reads the second one.
    constexpr const char* DECODED_EXTENSIONS[] = {"KHR_mesh_quantization", "KHR_texture_transform"};
    for (cgltf_size e = 0; e < data.extensions_required_count; ++e) {
        const std::string name = data.extensions_required[e];
        const auto decoded     = [&](const char* known) { return name == known; };
        if (std::none_of(std::begin(DECODED_EXTENSIONS), std::end(DECODED_EXTENSIONS), decoded)) {
            return "it requires " + name + ", which this importer does not decode";
        }
    }

    const auto undecoded = [](const cgltf_accessor* accessor) {
        if (!accessor) return false;
        return accessor->is_sparse || (accessor->buffer_view && !accessor->buffer_view->buffer->data);
    };
    const char* const NOT_DECODED = "it stores geometry, a skin or an animation in a sparse or compressed "
                                    "accessor, which this importer does not decode";
    // glTF allows an accessor without a view. It reads as zeros, and no buffer limits its count.
    const auto isBlank = [](const cgltf_accessor* accessor) {
        return accessor && !accessor->buffer_view && accessor->count > 1;
    };
    const char* const ALL_ZERO = "its positions, its indices or its key times are in no buffer view, so they "
                                 "are all zeros";
    for (cgltf_size m = 0; m < data.meshes_count; ++m) {
        for (cgltf_size p = 0; p < data.meshes[m].primitives_count; ++p) {
            const cgltf_primitive& primitive = data.meshes[m].primitives[p];
            if (undecoded(primitive.indices)) return NOT_DECODED;
            for (cgltf_size a = 0; a < primitive.attributes_count; ++a) {
                if (undecoded(primitive.attributes[a].data)) return NOT_DECODED;
            }
            // cgltf_validate refuses another attribute whose count is not that of the positions.
            if (isBlank(attributesOf(primitive).positions) || isBlank(primitive.indices)) return ALL_ZERO;
        }
    }
    for (cgltf_size s = 0; s < data.skins_count; ++s) {
        const cgltf_accessor* binds = data.skins[s].inverse_bind_matrices;
        if (undecoded(binds)) return NOT_DECODED;
        // cgltf_validate does not check that there is one matrix for each joint.
        if (binds && (binds->type != cgltf_type_mat4 || binds->count < data.skins[s].joints_count)) {
            return "a skin's inverse binds are not one 4x4 matrix a joint";
        }
    }
    for (cgltf_size a = 0; a < data.animations_count; ++a) {
        for (cgltf_size s = 0; s < data.animations[a].samplers_count; ++s) {
            const cgltf_animation_sampler& sampler = data.animations[a].samplers[s];
            if (undecoded(sampler.input) || undecoded(sampler.output)) return NOT_DECODED;
            if (isBlank(sampler.input)) return ALL_ZERO;
        }
    }
    return {};
}

} // namespace

std::vector<std::filesystem::path> filesNamedByGltf(const std::filesystem::path& path, ModelFiles which) {
    std::vector<std::filesystem::path> files;
    cgltf_options options{};
    cgltf_data* parsed = nullptr;
    const cgltf_result result = cgltf_parse_file(&options, path.string().c_str(), &parsed);
    const GltfData data(parsed, &cgltf_free);
    if (result != cgltf_result_success) return files;
    const auto add = [&](const char* uri) {
        const std::string file = fileOfUri(uri);
        if (!file.empty()) files.push_back(path.parent_path() / file);
    };
    for (cgltf_size b = 0; b < data->buffers_count; ++b) add(data->buffers[b].uri);
    if (which == ModelFiles::AndImages) {
        for (cgltf_size i = 0; i < data->images_count; ++i) add(data->images[i].uri);
    }
    return files;
}

std::unique_ptr<SourceModel> parseGltf(const std::string& path, const std::string& ref) {
    cgltf_options options{};
    cgltf_data*   parsed = nullptr;
    cgltf_result  result = cgltf_parse_file(&options, path.c_str(), &parsed);
    const GltfData data(parsed, &cgltf_free);
    if (result == cgltf_result_success) result = cgltf_load_buffers(&options, data.get(), path.c_str());
    if (result == cgltf_result_success && !countsLieInTheirBytes(*data)) result = cgltf_result_data_too_short;
    if (result == cgltf_result_success) result = cgltf_validate(data.get());
    if (result != cgltf_result_success) {
        LOG_ERROR("Model load failed '%s': %s", ref.c_str(), reasonOf(result));
        return nullptr;
    }
    if (const std::string unreadable = unreadableReason(*data); !unreadable.empty()) {
        LOG_ERROR("Model load failed '%s': %s", ref.c_str(), unreadable.c_str());
        return nullptr;
    }
    GltfReader reader(ref, data.get());
    return reader.read();
}

} // namespace Vkm::Engine::ModelReaders
