#ifndef LOCHFOLK_ARCHIVE_HPP
#define LOCHFOLK_ARCHIVE_HPP

#pragma once

#include <cstdint>
#include <cstddef>
#include <span>
#include <vector>
#include <iostream>
#include <memory>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <lochfolk/io.hpp>

namespace lochfolk
{
/**
 * @brief Archive base
 */
class archive : public std::enable_shared_from_this<archive>
{
protected:
    archive();

public:
    virtual ~archive();

    virtual std::vector<std::byte> read_bytes(std::int64_t offset) const = 0;

    virtual std::uint64_t get_file_size(
        std::int64_t offset
    ) const = 0;

    /**
     * @brief Creates a read-only handle holding the contents of an entry
     *
     * Archive entries are always read-only, regardless of the modes
     * requested by the caller.
     */
    virtual std::unique_ptr<file_handle> get_fh_of(
        std::int64_t offset
    ) const = 0;
};

/**
 * @brief ZIP archive
 */
class zip_archive : public archive
{
public:
    class minizip_error : public std::runtime_error
    {
    public:
        minizip_error(std::int32_t err);

        [[nodiscard]]
        static std::string translate_error(std::int32_t err);

        [[nodiscard]]
        std::int32_t error() const noexcept
        {
            return m_err;
        }

    private:
        std::int32_t m_err;
    };

    zip_archive();

    zip_archive(const zip_archive&) = delete;
    zip_archive(zip_archive&&) = delete;

    ~zip_archive();

    std::vector<std::byte> read_bytes(std::int64_t offset) const override;

    std::uint64_t get_file_size(std::int64_t offset) const override;

    void open(const std::filesystem::path& sys_path);

    void close() noexcept;

    bool goto_first() const;

    /**
     * @brief Goto next entry
     *
     * @return true No error
     * @return false End of file list
     */
    bool goto_next() const;

    /**
     * @brief Returns true is current entry is a directory
     */
    bool current_is_dir() const;

    /**
     * @brief Offset of current entry
     */
    std::int64_t current_offset() const;

    /**
     * @brief RAII helper for opening an entry
     */
    class [[nodiscard]] current_entry
    {
        friend class zip_archive;

        current_entry(const zip_archive& ar)
            : m_this(&ar),
              m_lock(ar.m_mutex)
        {
            m_this->open_entry_locked();
        }

        current_entry(const zip_archive& ar, std::int64_t offset)
            : m_this(&ar),
              m_lock(ar.m_mutex)
        {
            m_this->goto_entry_locked(offset);
            m_this->open_entry_locked();
        }

    public:
        current_entry() = delete;
        current_entry(const current_entry&) = delete;

        ~current_entry()
        {
            if(!m_closed)
                m_this->close_entry_locked();
        }

        [[nodiscard]]
        std::uint64_t file_size() const
        {
            return m_this->entry_file_size_locked();
        }

        [[nodiscard]]
        std::string_view filename() const
        {
            return m_this->entry_filename_locked();
        }

        [[nodiscard]]
        std::int64_t offset() const
        {
            return m_this->current_offset_locked();
        }

        /**
         * @brief Read data from current entry
         *
         * @param buf Buffer
         *
         * @return Bytes read
         */
        std::size_t read(std::span<std::byte> buf) const
        {
            return m_this->read_entry_locked(buf);
        }

        /**
         * @brief Close the entry and report validation failures
         *
         * Unlike the destructor, which closes on a best-effort basis while
         * unwinding, this checks the result of the minizip close (for example
         * a CRC mismatch) and throws.
         */
        void finish()
        {
            if(m_closed)
                return;

            m_closed = true;
            m_this->finish_entry_locked();
        }

    private:
        const zip_archive* m_this;
        std::unique_lock<std::shared_mutex> m_lock;
        bool m_closed = false;
    };

    [[nodiscard]]
    current_entry open_current() const
    {
        return current_entry(*this);
    }

    std::unique_ptr<file_handle> get_fh_of(
        std::int64_t offset
    ) const override;

private:
    // The *_locked helpers require the caller to hold m_mutex exclusively:
    // minizip keeps a mutable cursor and stream position in the shared handle,
    // so even read-only operations cannot run concurrently on it.
    void open_entry_locked() const;
    void close_entry_locked() const noexcept;
    void finish_entry_locked() const;

    std::size_t read_entry_locked(std::span<std::byte> buf) const;

    /**
     * @brief Uncompressed file size
     */
    std::uint64_t entry_file_size_locked() const;

    std::string_view entry_filename_locked() const;

    void goto_entry_locked(std::int64_t offset) const;

    std::int64_t current_offset_locked() const;

    struct handle_deleter
    {
        void operator()(void* stream) const noexcept;
    };

    struct stream_deleter
    {
        void operator()(void* stream) const noexcept;
    };

    std::unique_ptr<void, handle_deleter> m_handle;
    std::unique_ptr<void, stream_deleter> m_stream;

    mutable std::shared_mutex m_mutex;
    mutable std::unordered_map<std::int64_t, std::uint64_t> m_file_sizes;
};
} // namespace lochfolk

#endif
