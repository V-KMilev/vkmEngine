#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <istream>
#include <string>
#include <type_traits>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief Appends values to a byte buffer as they are in memory: in this machine's byte order, with no bytes between them.
 */
class ByteWriter {
    public:
        explicit ByteWriter(std::vector<uint8_t>& out) : m_out(out) {}
        ~ByteWriter() = default;

        ByteWriter(const ByteWriter& other) = delete;
        ByteWriter& operator=(const ByteWriter& other) = delete;

        ByteWriter(ByteWriter && other) = delete;
        ByteWriter& operator=(ByteWriter && other) = delete;

    public:
        template<typename T>
        void raw(const T& value) {
            static_assert(std::is_trivially_copyable_v<T>, "a value is written as it sits in memory");
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            m_out.insert(m_out.end(), bytes, bytes + sizeof(T));
        }

        template<typename T>
        void bulk(const std::vector<T>& values) {
            static_assert(std::is_trivially_copyable_v<T>, "a value is written as it sits in memory");
            const auto* bytes = reinterpret_cast<const uint8_t*>(values.data());
            m_out.insert(m_out.end(), bytes, bytes + values.size() * sizeof(T));
        }

        void chars(const std::string& value) { m_out.insert(m_out.end(), value.begin(), value.end()); }

    private:
        std::vector<uint8_t>& m_out;
};

/**
 * @brief Reads what ByteWriter wrote, from memory or from a stream.
 *
 * A read returns false when the value would go past the end, so a count from a damaged file never allocates more than there is.
 */
class ByteReader {
    public:
        ByteReader(const uint8_t* bytes, size_t size) : m_at(bytes), m_left(size) {}
        ByteReader(std::istream& in, uint64_t size) : m_in(&in), m_left(size) {}
        ~ByteReader() = default;

        ByteReader(const ByteReader& other) = delete;
        ByteReader& operator=(const ByteReader& other) = delete;

        ByteReader(ByteReader && other) = delete;
        ByteReader& operator=(ByteReader && other) = delete;

    public:
        template<typename T>
        bool raw(T& value) {
            static_assert(std::is_trivially_copyable_v<T>, "a value is read as it sits in memory");
            return readBytes(&value, sizeof(T));
        }

        template<typename T>
        bool bulk(std::vector<T>& values, uint64_t count) {
            static_assert(std::is_trivially_copyable_v<T>, "a value is read as it sits in memory");
            if (count > m_left / sizeof(T)) return false;
            values.resize(static_cast<size_t>(count));
            return readBytes(values.data(), values.size() * sizeof(T));
        }

        bool chars(std::string& value, uint64_t count) {
            if (count > m_left) return false;
            value.resize(static_cast<size_t>(count));
            return readBytes(value.data(), value.size());
        }

        uint64_t left() const { return m_left; }

    private:
        /// A stream that fails before the promised length has nothing more to give.
        bool readBytes(void* to, size_t bytes) {
            if (bytes > m_left) return false;
            if (bytes == 0) return true;
            if (m_in) {
                if (!m_in->read(static_cast<char*>(to), static_cast<std::streamsize>(bytes))) {
                    m_left = 0;
                    return false;
                }
            } else {
                std::memcpy(to, m_at, bytes);
                m_at += bytes;
            }
            m_left -= bytes;
            return true;
        }

    private:
        const uint8_t* m_at   = nullptr;  ///< For bytes in memory.
        std::istream*  m_in   = nullptr;  ///< For bytes from a stream.
        uint64_t       m_left = 0;
};

/**
 * @brief Read everything from the current position of @p in to its end, in one read.
 *
 * @param in  Opened as binary, and able to seek.
 * @param out Receives the bytes. A std::string or a std::vector<uint8_t>.
 * @return False when the stream could not be read to its end; nothing is allocated for one that cannot be read at all.
 */
template<typename Bytes>
bool readRest(std::istream& in, Bytes& out) {
    const std::streampos at = in.tellg();
    in.seekg(0, std::ios::end);
    const std::streampos end = in.tellg();
    in.seekg(at);
    // A folder opens on Linux, and says it is as long as a file can be.
    if (!in || end < at || (end > at && in.peek() == std::istream::traits_type::eof())) return false;
    out.resize(static_cast<size_t>(end - at));
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(in);
}

} // namespace Vkm::Engine
