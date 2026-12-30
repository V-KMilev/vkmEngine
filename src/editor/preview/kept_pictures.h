#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "resource/asset_type.h"

namespace Vkm::Engine {

class Resource;
class ResourceManager;

/// One asset that a kept picture shows.
struct PictureSource {
    AssetType   type = AssetType::Count;
    std::string name;
    uint64_t    key  = 0;  ///< The key of the asset's cooked file then (TableRow::cooked).

    bool operator==(const PictureSource& other) const {
        return type == other.type && key == other.key && name == other.name;
    }
};

/// What a kept picture was drawn from.
struct PictureMaking {
    uint64_t                   look = 0;  ///< A hash of KeptPictures::FORMAT, the look of the stage and the size of the picture.
    std::vector<PictureSource> sources;

    /**
     * @brief A hash of all the members.
     *
     * 0 only when there is no source, and such a picture is not kept.
     */
    uint64_t hash() const;
};

/// The two files of a kept picture.
struct KeptFiles {
    std::vector<uint8_t> png;
    std::string          making;  ///< JSON: the FORMAT, the PictureMaking, and the hash of the PNG it describes.
};

/// A kept picture, read back from its files.
struct KeptPicture {
    PictureMaking        making;
    uint32_t             side = 0;  ///< The edge, in pixels.
    std::vector<uint8_t> pixels;    ///< side x side RGBA8 pixels, with the bottom row first.
};

/**
 * @brief The previews' pictures kept on disk, at most one for each library asset.
 *
 * A picture can be used while every asset that it shows still has the same key in the library.
 *
 * Reads run on the thread pool, any number at once. Writes run one at a time, in order. When one fails, the log says so and the next ones still run.
 */
class KeptPictures {
    public:
        /// The result of a read.
        struct Answer {
            uint64_t             key  = 0;  ///< The preview key asked for.
            uint64_t             made = 0;  ///< The PictureMaking::hash of what was asked for.
            uint32_t             side = 0;
            std::vector<uint8_t> pixels;    ///< As KeptPicture::pixels. Empty when no kept picture fits.
        };

    public:
        KeptPictures();
        ~KeptPictures();

        KeptPictures(const KeptPictures& other) = delete;
        KeptPictures& operator=(const KeptPictures& other) = delete;

        KeptPictures(KeptPictures && other) = delete;
        KeptPictures& operator=(KeptPictures && other) = delete;

    public:
        /**
         * @brief Read the picture kept at @p path on a worker thread.
         *
         * nextAnswer() gives the result.
         *
         * @param key    The preview key that the answer is for.
         * @param path   From pathOf().
         * @param wanted What the picture must show (fits).
         */
        void read(uint64_t key, std::filesystem::path path, PictureMaking wanted);

        /// Take the oldest answer, if there is one.
        std::optional<Answer> nextAnswer();

        /**
         * @brief Write @p pixels as the picture of the first source of @p making.
         *
         * @param making What the picture was drawn from. Its first source names the file.
         * @param side   The edge, in pixels.
         * @param pixels side x side RGBA8 pixels in display values, with the bottom row first.
         */
        void write(PictureMaking making, uint32_t side, std::vector<uint8_t> pixels);

        /**
         * @brief Drop the answers that are still to come.
         *
         * Call it when the project or its assets are replaced.
         */
        void forget();

        /**
         * @brief Delete the pictures of the assets that the library does not have any more, on a worker thread.
         *
         * Nothing is deleted while the library is empty, because a cook may be about to fill it. In folder() itself, and in no folder below it, only a file with a name as pathOf() and makingPathOf() give it is deleted, and what a killed program left half written (WholeFileWrite::removeLeftovers).
         */
        static void removeUnread();

    public:
        static constexpr uint32_t FORMAT = 7;  ///< Raise it when a picture is drawn differently from the same assets.

        /// The pictures' folder, inside the project's folder of cooked files.
        static std::filesystem::path folder();

        /**
         * @brief The path that the picture of an asset is kept at.
         *
         * @param type The asset's kind.
         * @param name The asset's name in the library.
         * @return The PNG's path in folder().
         */
        static std::filesystem::path pathOf(AssetType type, const std::string& name);

        /**
         * @brief The path of the JSON file beside a kept picture.
         *
         * @param picture The PNG's path.
         * @return The same path, with the extension .json.
         */
        static std::filesystem::path makingPathOf(const std::filesystem::path& picture);

        /**
         * @brief The key that the library has for an asset now.
         *
         * For a texture, it is the one read as color.
         *
         * @param type The asset's kind.
         * @param name The asset's name.
         * @return The key (TableRow::cooked), or 0 when the library has no such asset.
         */
        static uint64_t keyInLibrary(AssetType type, const std::string& name);

        /**
         * @brief The key that the library has for @p asset, if the asset in memory is the same as its cooked file.
         *
         * A material is compared by its values, any other kind by the cooked file it was read from (Resource::cooked).
         *
         * @param type      The asset's kind.
         * @param asset     The asset in memory.
         * @param resources Gives the names of a material's maps.
         * @return The key. 0 when the library has no such asset, when the two differ, and for a hidden asset or a terrain, which the brushes change in memory.
         */
        static uint64_t keyInMemory(AssetType type, const Resource& asset, const ResourceManager& resources);

        /**
         * @brief Make the two files of a kept picture.
         *
         * @param making What the picture was drawn from.
         * @param side   The edge, in pixels.
         * @param pixels side x side RGBA8 pixels, with the bottom row first.
         * @return The files. The PNG is empty when it could not be made.
         */
        static KeptFiles encode(
            const PictureMaking& making,
            uint32_t side,
            const std::vector<uint8_t>& pixels
        );

        /**
         * @brief Read a kept picture from its two files.
         *
         * @param files Their bytes.
         * @return The picture. None when a file is broken, the image is not square, the FORMAT is another, or the JSON describes another PNG.
         */
        static std::optional<KeptPicture> decode(const KeptFiles& files);

        /**
         * @brief Whether a picture drawn from @p made can be used for @p wanted.
         *
         * It may show more than is asked for, while that has the same key in the library. What is not known is not asked for, such as the material of a mesh that is not loaded.
         *
         * @param made   What the kept picture was drawn from.
         * @param wanted What is asked for.
         * @return True when it can.
         */
        static bool fits(const PictureMaking& made, const PictureMaking& wanted);

    private:
        struct Shared;

    private:
        std::shared_ptr<Shared> m_shared;  ///< The worker threads share it, so a task may outlive this object.
};

} // namespace Vkm::Engine
