#ifndef LOCHFOLK_VFS_HPP
#define LOCHFOLK_VFS_HPP

#pragma once

#include <cstdint>
#include <ios>
#include <iosfwd>
#include <memory>
#include <stdexcept>
#include <string>
#include <filesystem>
#include "detail/config.hpp"
#include "path.hpp"
#include "stream.hpp"
#include "io.hpp"

namespace lochfolk
{
namespace detail
{
    class file_node;
} // namespace detail

class virtual_file_system
{
    struct vfs_data;

public:
#ifdef _MSC_VER
#    pragma warning(push)
// The exception is thrown from the library and caught by users, so its type
// information must be shared across the module boundary. The base class comes
// from the C++ runtime and is intentionally not exported.
#    pragma warning(disable : 4275)
#endif
    class LOCHFOLK_API error : public std::runtime_error
    {
    public:
        using runtime_error::runtime_error;

        /**
         * @brief Out-of-line key function for the exception type
         *
         * It makes the vtable and type_info single, emitted by the library
         * only. Without it every translation unit that catches the exception
         * would get its own copy, which breaks catching across a shared
         * library boundary on some platforms (libc++/macOS).
         */
        ~error() override;
    };
#ifdef _MSC_VER
#    pragma warning(pop)
#endif

    LOCHFOLK_API virtual_file_system();
    LOCHFOLK_API virtual_file_system(const virtual_file_system&) = delete;

    LOCHFOLK_API ~virtual_file_system();

    /**
     * @brief Path resolution
     *
     * Every member function interprets paths lexically, exactly like
     * std::filesystem::path::lexically_normal(): "." and ".." components and
     * redundant separators are resolved before the virtual tree is walked, and
     * only absolute paths are accepted. A relative path never matches a node
     * and cannot be mounted. The virtual tree contains no symbolic links, so
     * no other resolution semantics are possible or needed. For example
     * `exists("/a/./b")` and `exists("/a/../a/b")` both find the node "/a/b".
     *
     * Mount points are normalized the same way: `mount_string("/a/../b.txt")`
     * mounts the file at "/b.txt". A mount point that does not name a file
     * (the root directory, or a relative path) throws
     * virtual_file_system::error.
     */

    /**
     * @brief Mount a string constant
     *
     * The contents of @p str are copied (moved for the `std::string`
     * overload); the virtual file system owns them. The source may therefore
     * be a temporary, or be destroyed or modified once the call returns.
     *
     * The `const char*` overload requires a non-null pointer.
     *
     * @param p Absolute virtual path
     * @param str Contents; copied by the call
     * @param overwrite Replace an entry that already exists at @p p
     *
     * @throw std::invalid_argument if a null `const char*` is passed
     * @throw virtual_file_system::error if @p p is not an absolute file path
     */
    LOCHFOLK_API void mount_string(
        path_view p, std::string_view str, bool overwrite = true
    );
    LOCHFOLK_API void mount_string(
        path_view p, const char* str, bool overwrite = true
    );

    LOCHFOLK_API void mount_string(
        path_view p, std::string str, bool overwrite = true
    );

    /**
     * @brief Mount a string constant without copying it
     *
     * The virtual file system stores a non-owning view of @p str. The
     * referenced buffer must stay alive and must not be resized or reallocated
     * until the entry is replaced, removed, or the virtual file system is
     * destroyed; otherwise reading the entry is undefined behavior. In-place
     * writes to the referenced characters are allowed and are visible through
     * the VFS (concurrently writing while reading is a data race). Prefer
     * mount_string() unless the buffer is known to outlive the entry (for
     * instance a string literal or a static buffer).
     *
     * `std::string` rvalues cannot be passed directly: the overloads taking
     * `std::string&&` and `const std::string&&` are deleted, since the view
     * would dangle immediately. A temporary wrapped in `std::string_view`
     * cannot be detected and remains the caller's responsibility.
     *
     * The `const char*` overload requires a non-null pointer.
     *
     * @param p Absolute virtual path
     * @param str Contents; not copied
     * @param overwrite Replace an entry that already exists at @p p
     *
     * @throw std::invalid_argument if a null `const char*` is passed
     */
    LOCHFOLK_API void mount_string_view(
        path_view p, std::string_view str, bool overwrite = true
    );
    LOCHFOLK_API void mount_string_view(
        path_view p, const char* str, bool overwrite = true
    );

    void mount_string_view(path_view, std::string&&, bool = true) = delete;

    LOCHFOLK_API void mount_file(
        path_view p, const std::filesystem::path& sys_path, bool overwrite = true
    );

    /**
     * @brief Recursively mount a directory
     *
     * @param dir Must be a directory
     *
     * @throw virtual_file_system::error if @p p is not an absolute path
     */
    LOCHFOLK_API void mount_dir(
        path_view p, const std::filesystem::path& dir, bool overwrite = true
    );

    /**
     * @brief Mount the contents of a ZIP archive
     *
     * Directory entries are ignored. The names of file entries are validated
     * before anything is mounted: names that are absolute, empty, or contain
     * an empty, "." or ".." component are rejected with
     * virtual_file_system::error instead of escaping the mount point.
     *
     * @note If mounting fails for a reason other than an unsafe name (for
     * example an entry cannot be read), entries already mounted are kept.
     *
     * @throw virtual_file_system::error if @p p is not an absolute path or an
     * entry name is unsafe
     */
    LOCHFOLK_API void mount_archive(
        path_view p, const std::filesystem::path& sys_path, bool overwrite = true
    );

    [[nodiscard]]
    LOCHFOLK_API bool exists(path_view p) const;

    [[nodiscard]]
    LOCHFOLK_API bool is_directory(path_view p) const;

    /**
     * @brief Size of a virtual file in bytes
     *
     * @throw virtual_file_system::error if the path does not exist or an
     * archive entry has invalid metadata
     */
    [[nodiscard]]
    LOCHFOLK_API std::uint64_t file_size(path_view p) const;

    /**
     * @brief Remove a virtual file or directory
     *
     * @note This only removes the entry from the virtual file system. It does not delete the physical file.
     *
     * @param p Path
     * @return True if an entry was removed, false if it did not exist
     */
    LOCHFOLK_API bool remove(path_view p);

    /**
     * @brief Open a virtual file
     *
     * The returned handle is owned by the caller and stays usable after the
     * virtual file system is modified or destroyed.
     *
     * `flags` selects the access modes. Only files mounted from the host
     * file system can be opened for writing: string constants and archive
     * entries are always read-only, so a request for `file_flag::writable`
     * is silently reduced to `file_flag::readable` for them (check
     * `file_handle::writable()` or the result of `file_handle::write()`).
     *
     * If @p convert_crlf is `true`, CRLF sequences are translated to LF
     * while reading. The conversion is applied to every kind of entry and
     * is independent of the host platform.
     *
     * @throw virtual_file_system::error if the path does not exist, is a
     * directory, or an archive entry cannot be read (for example because its
     * data does not match the declared size or CRC)
     * @throw std::invalid_argument if no access mode is requested
     * @throw std::system_error if a host file cannot be opened
     */
    LOCHFOLK_API std::unique_ptr<file_handle> fopen(
        path_view p,
        file_flag flags = file_flag::readable,
        bool convert_crlf = false
    );

    /**
     * @brief Open a virtual file as an input stream
     *
     * The stream reads through a `file_handle`; no `std::filebuf` or
     * `std::stringbuf` is involved.
     *
     * Text mode is the default (as for `std::ifstream`): CRLF is translated
     * to LF, identically on every platform. Pass `std::ios_base::binary` to
     * read the raw bytes. `tellg()` and `seekg()` always use the raw byte
     * offsets of the underlying file, so a CRLF pair advances the position by
     * two.
     *
     * @param p Path
     * @param mode `in` (text, the default) or `in|binary`; requesting
     * `out`/`app`/`trunc` throws `std::invalid_argument`
     *
     * @throw virtual_file_system::error if the path does not exist, is a
     * directory, or an archive entry cannot be read
     * @throw std::invalid_argument if a write mode is requested
     * @throw std::system_error if a host file cannot be opened
     */
    LOCHFOLK_API ivfstream open(
        path_view p, std::ios_base::openmode mode = std::ios_base::in
    );

    /**
     * @brief Read a whole virtual file into a string
     *
     * @param p Path
     * @param convert_crlf Convert CRLF to LF while reading
     *
     * @throw virtual_file_system::error if the path does not exist or cannot
     * be read
     */
    [[nodiscard]]
    LOCHFOLK_API std::string read_string(path_view p, bool convert_crlf = true);

    /**
     * @brief List all files for debugging
     */
    LOCHFOLK_API void list_files(std::ostream& os);

private:
    vfs_data* m_vfs_data;
};

class access_context
{
public:
    access_context() = delete;

    LOCHFOLK_API access_context(access_context&& other) noexcept;

    LOCHFOLK_API access_context(const access_context&);

    LOCHFOLK_API access_context(virtual_file_system& vfs);

    [[nodiscard]]
    const path& current_path() const noexcept
    {
        return m_current;
    }

    LOCHFOLK_API void current_path(path_view pv);

    LOCHFOLK_API path to_fullpath(path_view pv) const;

    [[nodiscard]]
    virtual_file_system& get_vfs() const noexcept
    {
        return *m_vfs;
    }

    [[nodiscard]]
    bool exists(path_view p) const
    {
        return m_vfs->exists(to_fullpath(p));
    }

    [[nodiscard]]
    bool is_directory(path_view p) const
    {
        return m_vfs->is_directory(to_fullpath(p));
    }

    [[nodiscard]]
    std::uint64_t file_size(path_view p) const
    {
        return m_vfs->file_size(to_fullpath(p));
    }

    bool remove(path_view p) const
    {
        return m_vfs->remove(to_fullpath(p));
    }

    [[nodiscard]]
    std::unique_ptr<file_handle> fopen(
        path_view p,
        file_flag flags = file_flag::readable,
        bool convert_crlf = false
    ) const
    {
        return m_vfs->fopen(to_fullpath(p), flags, convert_crlf);
    }

    [[nodiscard]]
    ivfstream open(
        path_view p, std::ios_base::openmode mode = std::ios_base::in
    ) const
    {
        return m_vfs->open(to_fullpath(p), mode);
    }

    [[nodiscard]]
    std::string read_string(
        path_view p, bool convert_crlf = true
    )
    {
        return m_vfs->read_string(to_fullpath(p), convert_crlf);
    }

private:
    virtual_file_system* m_vfs;
    path m_current;
};
} // namespace lochfolk

#endif
