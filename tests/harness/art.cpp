#include "harness/art.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>
#include <tuple>

#include <nlohmann/json.hpp>

#include "io/json/json_file.h"

#include "harness/gltf.h"
#include "harness/scratch.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace Vkm::Test {

namespace {

void appendTo(void* context, void* data, int size) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size));
}

template<typename T>
void put(std::string& out, T value) {
    out.append(reinterpret_cast<const char*>(&value), sizeof(T));
}

template<typename Each>
std::string fbxArray(const char* key, size_t count, Each&& each) {
    std::ostringstream out;
    out << "\t\t" << key << ": *" << count << " {\n\t\t\ta: ";
    for (size_t i = 0; i < count; ++i) out << (i ? "," : "") << each(i);
    out << "\n\t\t}\n";
    return out.str();
}

} // namespace

void writeImage(
    const std::filesystem::path& path,
    int width,
    int height,
    int channels,
    const std::vector<uint8_t>& pixels
) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::string file      = path.string();
    const std::string extension = path.extension().string();
    const int stride = width * channels;
    if (extension == ".png") stbi_write_png(file.c_str(), width, height, channels, pixels.data(), stride);
    if (extension == ".jpg") stbi_write_jpg(file.c_str(), width, height, channels, pixels.data(), 100);
    if (extension == ".tga") stbi_write_tga(file.c_str(), width, height, channels, pixels.data());
    if (extension == ".bmp") stbi_write_bmp(file.c_str(), width, height, channels, pixels.data());
}

std::string pngBytes(int width, int height, int channels, const std::vector<uint8_t>& pixels) {
    std::string out;
    stbi_write_png_to_func(&appendTo, &out, width, height, channels, pixels.data(), width * channels);
    return out;
}

void writeImage16(
    const std::filesystem::path& path,
    int width,
    int height,
    int channels,
    const std::vector<uint16_t>& samples
) {
    // PNG's numbers are big-endian. A chunk's CRC covers its type and its data.
    const auto bigEndian = [](std::string& out, uint32_t value, int bytes) {
        for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8) {
            out += static_cast<char>((value >> shift) & 0xFF);
        }
    };
    const auto chunk = [&](std::string& out, const char* type, const std::string& data) {
        std::string typed = std::string(type) + data;
        const unsigned int crc = stbiw__crc32(
            reinterpret_cast<unsigned char*>(typed.data()),
            static_cast<int>(typed.size())
        );
        bigEndian(out, static_cast<uint32_t>(data.size()), 4);
        out += typed;
        bigEndian(out, crc, 4);
    };
    constexpr uint8_t COLOR_TYPES[] = {0, 0, 4, 2, 6};  // by channel count: gray, gray and alpha, RGB, RGBA

    std::string rows;
    const size_t perRow = static_cast<size_t>(width) * static_cast<size_t>(channels);
    for (int y = 0; y < height; ++y) {
        rows += '\0';  // no filter
        for (size_t i = 0; i < perRow; ++i) bigEndian(rows, samples[static_cast<size_t>(y) * perRow + i], 2);
    }
    int packedLength = 0;
    unsigned char* packed = stbi_zlib_compress(
        reinterpret_cast<unsigned char*>(rows.data()),
        static_cast<int>(rows.size()),
        &packedLength,
        8
    );
    const std::string pixels(reinterpret_cast<const char*>(packed), static_cast<size_t>(packedLength));
    STBIW_FREE(packed);

    std::string header;
    bigEndian(header, static_cast<uint32_t>(width), 4);
    bigEndian(header, static_cast<uint32_t>(height), 4);
    // Bit depth, color type, compression, filter, interlace.
    header += {16, static_cast<char>(COLOR_TYPES[channels]), 0, 0, 0};
    std::string file = "\x89PNG\r\n\x1a\n";
    chunk(file, "IHDR", header);
    chunk(file, "IDAT", pixels);
    chunk(file, "IEND", {});
    writeText(path, file);
}

void writeHdr(const std::filesystem::path& path, int width, int height, const std::vector<float>& rgb) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    stbi_write_hdr(path.string().c_str(), width, height, 3, rgb.data());
}

void writeWav(
    const std::filesystem::path& path,
    uint32_t rate,
    uint16_t channels,
    const std::vector<int16_t>& samples
) {
    const auto data = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    std::string out = "RIFF";
    put<uint32_t>(out, 36 + data);
    out += "WAVEfmt ";
    put<uint32_t>(out, 16);
    put<uint16_t>(out, 1);  // PCM
    put<uint16_t>(out, channels);
    put<uint32_t>(out, rate);
    put<uint32_t>(out, rate * channels * 2);
    put<uint16_t>(out, static_cast<uint16_t>(channels * 2));
    put<uint16_t>(out, 16);
    out += "data";
    put<uint32_t>(out, data);
    out.append(reinterpret_cast<const char*>(samples.data()), data);
    writeText(path, out);
}

std::vector<Face> boxFaces(const glm::vec3& low, const glm::vec3& high) {
    const auto at = [&](int x, int y, int z) {
        return glm::vec3(x ? high.x : low.x, y ? high.y : low.y, z ? high.z : low.z);
    };
    const glm::vec2 uv[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    std::vector<Face> faces = {
        {{at(1, 0, 1), at(1, 0, 0), at(1, 1, 0), at(1, 1, 1)}, {1, 0, 0}, {}},
        {{at(0, 0, 0), at(0, 0, 1), at(0, 1, 1), at(0, 1, 0)}, {-1, 0, 0}, {}},
        {{at(0, 1, 1), at(1, 1, 1), at(1, 1, 0), at(0, 1, 0)}, {0, 1, 0}, {}},
        {{at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1)}, {0, -1, 0}, {}},
        {{at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1)}, {0, 0, 1}, {}},
        {{at(1, 0, 0), at(0, 0, 0), at(0, 1, 0), at(1, 1, 0)}, {0, 0, -1}, {}},
    };
    for (Face& face : faces) {
        for (int k = 0; k < 4; ++k) face.uvs[k] = uv[k];
    }
    return faces;
}

std::string objText(const std::vector<Face>& faces) {
    std::ostringstream out;
    for (const Face& face : faces) {
        for (const glm::vec3& p : face.corners) out << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
        for (const glm::vec2& t : face.uvs) out << "vt " << t.x << ' ' << t.y << '\n';
        out << "vn " << face.normal.x << ' ' << face.normal.y << ' ' << face.normal.z << '\n';
    }
    for (size_t f = 0; f < faces.size(); ++f) {
        out << 'f';
        for (size_t k = 1; k <= 4; ++k) out << ' ' << f * 4 + k << '/' << f * 4 + k << '/' << f + 1;
        out << '\n';
    }
    return out.str();
}

std::string fbxText(const std::vector<Face>& faces, size_t depth, const std::string& texture) {
    // The file is Z up in centimeters, so the point (x, y, z) is written as (x, -z, y) * 100.
    const auto file = [](const glm::vec3& v, float scale) { return glm::vec3(v.x, -v.z, v.y) * scale; };
    std::vector<glm::vec3> corners;
    std::vector<int>       polygon;
    std::map<std::tuple<float, float, float>, int> known;
    for (const Face& face : faces) {
        for (int k = 0; k < 4; ++k) {
            const glm::vec3 p = file(face.corners[k], 100.0f);
            const auto key    = std::make_tuple(p.x, p.y, p.z);
            if (!known.count(key)) {
                known[key] = static_cast<int>(corners.size());
                corners.push_back(p);
            }
            // The last corner of a polygon is written as -(index + 1).
            polygon.push_back(k == 3 ? -known[key] - 1 : known[key]);
        }
    }
    std::ostringstream out;
    out << "; FBX 7.4.0 project file\n"
           "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n}\n"
           "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
           "\t\tP: \"UpAxis\", \"int\", \"Integer\", \"\",2\n"
           "\t\tP: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
           "\t\tP: \"FrontAxis\", \"int\", \"Integer\", \"\",1\n"
           "\t\tP: \"FrontAxisSign\", \"int\", \"Integer\", \"\",-1\n"
           "\t\tP: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n"
           "\t\tP: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
           "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",1\n"
           "\t}\n}\n"
           "Objects:  {\n"
           "\tGeometry: 100, \"Geometry::Box\", \"Mesh\" {\n";
    out << fbxArray("Vertices", corners.size() * 3, [&](size_t i) {
        return corners[i / 3][static_cast<int>(i % 3)];
    });
    out << fbxArray("PolygonVertexIndex", polygon.size(), [&](size_t i) { return polygon[i]; });
    out << "\t\tGeometryVersion: 124\n"
           "\t\tLayerElementNormal: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"\"\n"
           "\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"Direct\"\n";
    out << fbxArray("Normals", faces.size() * 12, [&](size_t i) {
        return file(faces[i / 12].normal, 1.0f)[static_cast<int>(i % 3)];
    });
    out << "\t\t}\n"
           "\t\tLayerElementUV: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"map\"\n"
           "\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"Direct\"\n";
    out << fbxArray("UV", faces.size() * 8, [&](size_t i) {
        return faces[i / 8].uvs[(i % 8) / 2][static_cast<int>(i % 2)];
    });
    out << "\t\t}\n"
           "\t\tLayer: 0 {\n\t\t\tVersion: 100\n"
           "\t\t\tLayerElement:  {\n\t\t\t\tType: \"LayerElementNormal\"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n"
           "\t\t\tLayerElement:  {\n\t\t\t\tType: \"LayerElementUV\"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n"
           "\t\t}\n"
           "\t}\n"
           "\tModel: 200, \"Model::Box\", \"Mesh\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n\t\t}\n\t}\n";
    for (size_t n = 0; n < depth; ++n) {
        out << "\tModel: " << 300 + n << ", \"Model::Null" << n << "\", \"Null\" {\n\t\tVersion: 232\n\t}\n";
    }
    if (!texture.empty()) {
        std::string windows = texture;
        std::replace(windows.begin(), windows.end(), '/', '\\');
        out << "\tMaterial: 400, \"Material::Paint\", \"\" {\n\t\tVersion: 102\n\t\tShadingModel: \"phong\"\n\t}\n"
               "\tTexture: 500, \"Texture::Paint\", \"\" {\n\t\tType: \"TextureVideoClip\"\n\t\tVersion: 202\n"
            << "\t\tFileName: \"C:\\art\\" << windows << "\"\n"
            << "\t\tRelativeFilename: \"" << windows << "\"\n\t}\n";
    }
    out << "}\n"
           "Connections:  {\n\tC: \"OO\",100,200\n";
    if (!texture.empty()) out << "\tC: \"OO\",400,200\n\tC: \"OP\",500,400, \"DiffuseColor\"\n";
    // Each empty node is the child of the one before it, and the box is under the last.
    for (size_t n = 0; n < depth; ++n) {
        out << "\tC: \"OO\"," << 300 + n << "," << (n ? 300 + n - 1 : 0) << "\n";
    }
    out << "\tC: \"OO\",200," << (depth ? 300 + depth - 1 : 0) << "\n}\n";
    return out.str();
}

std::string boxGlb(const glm::vec3& low, const glm::vec3& high) {
    Gltf gltf;
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(low, high))}});
    gltf.add("scenes", {{"nodes", {0}}});
    return gltf.binary();
}

std::string riggedGltf() {
    Gltf gltf;
    const std::vector<Face> faces = boxFaces({-0.25f, 0.0f, -0.25f}, {0.25f, 2.0f, 0.25f});
    std::vector<glm::u8vec4> joints;
    std::vector<glm::vec4>   weights;
    for (const Face& face : faces) {
        for (const glm::vec3& p : face.corners) {
            const bool top = p.y > 1.0f;
            joints.push_back(top ? glm::u8vec4(1, 0, 0, 0) : glm::u8vec4(0, 0, 0, 0));
            weights.push_back(top ? glm::vec4(0.75f, 0.25f, 0.0f, 0.0f) : glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
        }
    }
    const int mesh = addMesh(gltf, faces);
    nlohmann::json& attributes = gltf.doc["meshes"][mesh]["primitives"][0]["attributes"];
    attributes["JOINTS_0"]     = gltf.joints(joints);
    attributes["WEIGHTS_0"]    = gltf.vec4s(weights);

    glm::mat4 spineBind(1.0f);
    spineBind[3] = glm::vec4(0.0f, -1.0f, 0.0f, 1.0f);
    gltf.add("nodes", {{"name", "root"}, {"children", {1, 3}}});
    gltf.add("nodes", {{"name", "hip"}, {"children", {2}}});
    gltf.add("nodes", {{"name", "spine"}, {"translation", {0.0, 1.0, 0.0}}});
    gltf.add("nodes", {{"name", "body"}, {"mesh", mesh}, {"skin", 0}});
    const int binds = gltf.mat4s({glm::mat4(1.0f), spineBind});
    gltf.add("skins", {{"joints", {1, 2}}, {"inverseBindMatrices", binds}});
    gltf.add("scenes", {{"nodes", {0}}});

    const float half = std::sqrt(0.5f);
    nlohmann::json samplers = nlohmann::json::array();
    samplers.push_back({{"input", gltf.floats({0.0f, 1.0f})},
                        {"output", gltf.vec4s({{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, half, half}})}});
    samplers.push_back({{"input", gltf.floats({0.0f, 0.5f, 1.0f})},
                        {"output", gltf.vec3s({glm::vec3(0.0f), {0.0f, 0.5f, 0.0f}, glm::vec3(0.0f)})}});
    gltf.add("animations", {
        {"name", "sway"},
        {"samplers", samplers},
        {"channels", {{{"sampler", 0}, {"target", {{"node", 2}, {"path", "rotation"}}}},
                      {{"sampler", 1}, {"target", {{"node", 1}, {"path", "translation"}}}}}},
    });
    return gltf.text();
}

std::string motionGltf() {
    nlohmann::json document = Engine::parseJson(riggedGltf());
    for (nlohmann::json& node : document["nodes"]) {
        node.erase("mesh");
        node.erase("skin");
    }
    document.erase("meshes");
    document.erase("skins");
    return document.dump();
}

} // namespace Vkm::Test
