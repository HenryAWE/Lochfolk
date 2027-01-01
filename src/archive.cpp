#include "archive.hpp"
#include <algorithm>
#include <cassert>
#include <limits>
#include <span>
#include <filesystem>
#include <mz.h>
#include <mz_zip.h>
#include <mz_strm_os.h>
#include <lochfolk/io.hpp>
#include "fh/bytes.hpp"

namespace lochfolk
{
archive::archive() = default;

archive::~archive() = default;

namespace detail
{
    const mz_zip_file& get_entry_info(void* handle)
    {
        mz_zip_file* ptr = nullptr;
        int err = mz_zip_entry_get_info(handle, &ptr);
        if(err != MZ_OK)
            throw zip_archive::minizip_error(err);
        assert(ptr != nullptr);
        return *ptr;
    }
} // namespace detail

zip_archive::minizip_error::minizip_error(std::int32_t err)
    : runtime_error(translate_error(err)), m_err(err) {}

std::string zip_archive::minizip_error::translate_error(std::int32_t err)
{
#define LOCHFOLK_TRANSLATE_MZ_ERROR(name) \
    case name: return #name

    switch(err)
    {
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_OK);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_STREAM_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_DATA_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_MEM_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_BUF_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_VERSION_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_END_OF_LIST);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_END_OF_STREAM);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_PARAM_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_FORMAT_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_INTERNAL_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_CRC_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_CRYPT_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_EXIST_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_PASSWORD_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_SUPPORT_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_HASH_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_OPEN_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_CLOSE_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_SEEK_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_TELL_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_READ_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_WRITE_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_SIGN_ERROR);
        LOCHFOLK_TRANSLATE_MZ_ERROR(MZ_SYMLINK_ERROR);

    [[unlikely]]
    default:
        return "MZ_ERROR(" + std::to_string(err) + ')';
    }

#undef LOCHFOLK_TRANSLATE_MZ_ERROR
}

zip_archive::zip_archive()
    : m_handle(mz_zip_create()),
      m_stream(mz_stream_os_create())
{}

zip_archive::~zip_archive()
{
    close();
    m_handle.reset();
    m_stream.reset();
}

std::vector<std::byte> zip_archive::read_bytes(std::int64_t offset) const
{
    auto entry = current_entry(*this, offset);

    const std::uint64_t declared = entry.file_size();
    if(declared > std::numeric_limits<std::size_t>::max()) [[unlikely]]
        throw minizip_error(MZ_FORMAT_ERROR);

    const std::size_t expected = static_cast<std::size_t>(declared);
    constexpr std::size_t chunk_size = 64 * 1024;
    std::vector<std::byte> result;

    // Grow the buffer only as data actually arrives. Never size it from the
    // archive's self-declared (and therefore untrusted) uncompressed size.
    while(result.size() < expected)
    {
        const std::size_t old_size = result.size();
        const std::size_t want = std::min(
            chunk_size, expected - old_size
        );
        result.resize(old_size + want);

        const std::size_t got = entry.read(
            std::span<std::byte>(result.data() + old_size, want)
        );
        result.resize(old_size + got);
        if(got < want)
            break;
    }

    if(result.size() != expected) [[unlikely]]
        throw minizip_error(MZ_DATA_ERROR);

    std::byte extra{};
    if(entry.read(std::span<std::byte>(&extra, 1)) != 0) [[unlikely]]
        throw minizip_error(MZ_DATA_ERROR);

    // Validate the CRC (and the consumed compressed size) before returning
    // the data. A corrupt archive must not be served as valid content.
    entry.finish();

    return result;
}

std::uint64_t zip_archive::get_file_size(std::int64_t offset) const
{
    {
        std::shared_lock lock(m_mutex);
        if(auto it = m_file_sizes.find(offset); it != m_file_sizes.end())
            return it->second;
    }

    std::unique_lock lock(m_mutex);
    if(auto it = m_file_sizes.find(offset); it != m_file_sizes.end())
        return it->second;

    goto_entry_locked(offset);
    const std::uint64_t size = entry_file_size_locked();
    m_file_sizes.emplace(offset, size);

    return size;
}

void zip_archive::open(const std::filesystem::path& sys_path)
{
    std::unique_lock lock(m_mutex);
    m_file_sizes.clear();

    std::int32_t err = mz_stream_os_open(
        m_stream.get(),
        reinterpret_cast<const char*>(sys_path.u8string().c_str()),
        MZ_OPEN_MODE_READ
    );
    if(err != MZ_OK)
        throw minizip_error(err);

    err = mz_zip_open(m_handle.get(), m_stream.get(), MZ_OPEN_MODE_READ);
    if(err != MZ_OK)
        throw minizip_error(err);
}

void zip_archive::close() noexcept
{
    std::unique_lock lock(m_mutex);

    mz_zip_close(m_handle.get());
    mz_stream_os_close(m_stream.get());
    m_file_sizes.clear();
}

bool zip_archive::goto_first() const
{
    std::unique_lock lock(m_mutex);

    std::int32_t err = mz_zip_goto_first_entry(m_handle.get());
    if(err == MZ_END_OF_LIST)
        return false;
    else if(err == MZ_OK)
        return true;
    else [[unlikely]]
        throw minizip_error(err);
}

bool zip_archive::goto_next() const
{
    std::unique_lock lock(m_mutex);

    std::int32_t err = mz_zip_goto_next_entry(m_handle.get());
    if(err == MZ_END_OF_LIST)
        return false;
    else if(err == MZ_OK)
        return true;
    else [[unlikely]]
        throw minizip_error(err);
}

void zip_archive::goto_entry_locked(std::int64_t offset) const
{
    int err = mz_zip_goto_entry(m_handle.get(), offset);
    if(err != MZ_OK)
        throw minizip_error(err);
}

bool zip_archive::current_is_dir() const
{
    std::unique_lock lock(m_mutex);

    return mz_zip_entry_is_dir(m_handle.get()) == MZ_OK;
}

std::int64_t zip_archive::current_offset() const
{
    std::unique_lock lock(m_mutex);

    return current_offset_locked();
}

std::int64_t zip_archive::current_offset_locked() const
{
    return mz_zip_get_entry(m_handle.get());
}

std::unique_ptr<file_handle> zip_archive::get_fh_of(std::int64_t offset) const
{
    // Snapshot the entry so that the handle is independent of the archive's
    // current entry cursor.
    return make_fh_bytes(read_bytes(offset));
}

void zip_archive::open_entry_locked() const
{
    int err = mz_zip_entry_read_open(m_handle.get(), false, nullptr);
    if(err != MZ_OK)
        throw minizip_error(err);
}

std::size_t zip_archive::read_entry_locked(std::span<std::byte> buf) const
{
    // mz_zip_entry_read() reports MZ_PARAM_ERROR for a zero-length request,
    // so zero-sized entries must be handled before reaching minizip.
    if(buf.empty()) [[unlikely]]
        return 0;

    constexpr std::size_t chunk_size = 1024 * 1024;
    std::size_t total = 0;
    while(total < buf.size())
    {
        const std::size_t chunk = std::min(
            chunk_size, buf.size() - total
        );
        const std::int32_t result = mz_zip_entry_read(
            m_handle.get(),
            buf.data() + total,
            static_cast<std::int32_t>(chunk)
        );
        if(result < 0)
            throw minizip_error(result);

        total += static_cast<std::size_t>(result);
        if(result == 0)
            break;
    }

    return total;
}

std::uint64_t zip_archive::entry_file_size_locked() const
{
    const auto& info = detail::get_entry_info(m_handle.get());

    if(info.uncompressed_size < 0 || info.compressed_size < 0) [[unlikely]]
        throw minizip_error(MZ_FORMAT_ERROR);

    return static_cast<std::uint64_t>(info.uncompressed_size);
}

std::string_view zip_archive::entry_filename_locked() const
{
    const auto& info = detail::get_entry_info(m_handle.get());

    return std::string_view(info.filename, info.filename_size);
}

void zip_archive::close_entry_locked() const noexcept
{
    mz_zip_entry_close(m_handle.get());
}

void zip_archive::finish_entry_locked() const
{
    const std::int32_t err = mz_zip_entry_close(m_handle.get());
    if(err != MZ_OK)
        throw minizip_error(err);
}

void zip_archive::handle_deleter::operator()(void* handle) const noexcept
{
    if(!handle) [[unlikely]]
        return;
    mz_zip_delete(&handle);
}

void zip_archive::stream_deleter::operator()(void* stream) const noexcept
{
    if(!stream) [[unlikely]]
        return;
    mz_stream_os_delete(&stream);
}
} // namespace lochfolk
