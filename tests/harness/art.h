#pragma once

// Source art written by code, in the form a modeling or paint program saves it.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace Vkm::Test {

/**
 * @brief Write @p pixels as a png, jpg, tga or bmp, as @p path's extension says.
 *
 * @param path     Its missing folders are made.
 * @param width    Texels across.
 * @param height   Texels down. The first row is the top one.
 * @param channels 1 gray, 2 gray and alpha, 3 RGB, 4 RGBA.
 * @param pixels   width * height * channels bytes.
 */
void writeImage(
    const std::filesystem::path& path,
    int width,
    int height,
    int channels,
    const std::vector<uint8_t>& pixels
);

/// Return the bytes of a PNG file holding @p pixels, laid out as writeImage takes them.
std::string pngBytes(int width, int height, int channels, const std::vector<uint8_t>& pixels);

/**
 * @brief Write @p samples as a 16-bit PNG.
 *
 * @param path     Its missing folders are made.
 * @param width    Texels across.
 * @param height   Texels down. The first row is the top one.
 * @param channels 1 gray, 2 gray and alpha, 3 RGB, 4 RGBA.
 * @param samples  width * height * channels levels, where 65535 is the brightest.
 */
void writeImage16(
    const std::filesystem::path& path,
    int width,
    int height,
    int channels,
    const std::vector<uint16_t>& samples
);

/**
 * @brief Write @p rgb as a Radiance .hdr file, whose texels hold one exponent for all three channels.
 *
 * @param path   Its missing folders are made.
 * @param width  Texels across.
 * @param height Texels down. The first row is the top one.
 * @param rgb    width * height * 3 values.
 */
void writeHdr(const std::filesystem::path& path, int width, int height, const std::vector<float>& rgb);

/**
 * @brief Write a 16-bit PCM wav.
 *
 * @param path     Where to write it.
 * @param rate     Frames a second.
 * @param channels How many channels are interleaved.
 * @param samples  The samples frame by frame, each frame holding one sample of every channel.
 */
void writeWav(
    const std::filesystem::path& path,
    uint32_t rate,
    uint16_t channels,
    const std::vector<int16_t>& samples
);

/**
 * @brief One face of a solid: four corners, counter-clockwise seen from outside.
 *
 * V runs up the image, as OBJ and FBX store it.
 */
struct Face {
    glm::vec3 corners[4];
    glm::vec3 normal;
    glm::vec2 uvs[4];
};

/// Return the six faces of a box, in meters and Y up.
std::vector<Face> boxFaces(const glm::vec3& low, const glm::vec3& high);

/// Return @p faces as the text of an OBJ, in meters and Y up.
std::string objText(const std::vector<Face>& faces);

/**
 * @brief Return @p faces as the text of an FBX in centimeters with Z up.
 *
 * @param faces   The solid, written as one mesh.
 * @param depth   How many empty nodes the solid stands under, each the child of the one before.
 * @param texture The picture the material's color reads, from the file's folder, written with Windows separators. Empty writes no material.
 */
std::string fbxText(const std::vector<Face>& faces, size_t depth = 0, const std::string& texture = {});

/// Return a .glb of one box from @p low to @p high: one mesh, under the one node of its one scene.
std::string boxGlb(const glm::vec3& low, const glm::vec3& high);

/**
 * @brief Return a skinned glTF: a box two meters tall, bound to a hip and to a spine above it.
 *
 * The top corners follow the spine with three quarters of their weight. In the one second of its clip "sway" the spine makes a quarter turn about Z, and the hip rises half a meter by 0.5 s and comes back down.
 *
 * @return The .gltf text.
 */
std::string riggedGltf();

/// @return The .gltf of riggedGltf()'s motion alone, with no mesh and no rig.
std::string motionGltf();

} // namespace Vkm::Test
