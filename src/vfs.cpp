#include <lochfolk/vfs.hpp>
#include <array>
#include <cassert>
#include <memory>
#include <span>
#include <stdexcept>
#include "errmsg.hpp"
#include "file_node.hpp"
#include "fh/crlf.hpp"

namespace lochfolk
{
namespace
{
    /**
     * @brief Whether an archive entry name is safe to mount below the base
     *
     * Rejects absolute names and any empty, "." or ".." component. Such names
     * would otherwise escape the mount point or create literal dot nodes via
     * path composition (Zip-Slip).
     */
    bool is_safe_archive_entry(std::string_view name) noexcept
    {
        if(name.empty() || name.front() == path_view::separator)
            return false;

        std::size_t start = 0;
        for(;;)
        {
            const std::size_t sep = name.find(path_view::separator, start);
            const std::string_view component = name.substr(
                start,
                sep == std::string_view::npos
                    ? std::string_view::npos
                    : sep - start
            );

            if(component.empty() || component == "." || component == "..")
                return false;

            if(sep == std::string_view::npos)
                return true;

            start = sep + 1;
        }
    }
} // namespace

virtual_file_system::error::~error() = default;

struct virtual_file_system::vfs_data
{
    detail::file_node root;

    vfs_data()
        : root(nullptr, std::in_place_type<file_data::directory>) {}
};

virtual_file_system::virtual_file_system()
    : m_vfs_data(new vfs_data())
{
    assert(m_vfs_data->root.is_directory());
}

virtual_file_system::~virtual_file_system()
{
    delete m_vfs_data;
}

void virtual_file_system::mount_string(
    path_view p, std::string_view str, bool overwrite
)
{
    // Copy the contents: the VFS owns them, so the source may be temporary.
    mount_impl(
        m_vfs_data->root,
        p,
        overwrite,
        std::in_place_type<file_data::string_constant>,
        std::string(str)
    );
}

void virtual_file_system::mount_string(
    path_view p, const char* str, bool overwrite
)
{
    if(!str) [[unlikely]]
        throw std::invalid_argument(
            "lochfolk: mount_string() requires a non-null string"
        );

    mount_string(
        p,
        std::string_view(str),
        overwrite
    );
}

void virtual_file_system::mount_string(
    path_view p, std::string str, bool overwrite
)
{
    mount_impl(
        m_vfs_data->root,
        p,
        overwrite,
        std::in_place_type<file_data::string_constant>,
        std::move(str)
    );
}

void virtual_file_system::mount_string_view(
    path_view p, std::string_view str, bool overwrite
)
{
    // Non-owning: the caller guarantees the contents outlive the entry.
    mount_impl(
        m_vfs_data->root,
        p,
        overwrite,
        std::in_place_type<file_data::string_constant>,
        str
    );
}

void virtual_file_system::mount_string_view(
    path_view p, const char* str, bool overwrite
)
{
    if(!str) [[unlikely]]
        throw std::invalid_argument(
            "lochfolk: mount_string_view() requires a non-null string"
        );

    mount_string_view(p, std::string_view(str), overwrite);
}

void virtual_file_system::mount_file(
    path_view p, const std::filesystem::path& sys_path, bool overwrite
)
{
    namespace stdfs = std::filesystem;

    if(!stdfs::exists(sys_path))
    {
        throw error(stdfs_err_msg(sys_path, " does not exist"));
    }
    else if(stdfs::is_regular_file(sys_path))
    {
        mount_impl(
            m_vfs_data->root,
            p,
            overwrite,
            std::in_place_type<file_data::sys_file>,
            stdfs::absolute(sys_path)
        );
    }
    else
    {
        throw error(stdfs_err_msg({}, sys_path, " is not a regular file"));
    }
}

void virtual_file_system::mount_dir(
    path_view p, const std::filesystem::path& dir, bool overwrite
)
{
    namespace stdfs = std::filesystem;

    if(!stdfs::is_directory(dir))
    {
        throw error(stdfs_err_msg(dir, " is not a directory"));
    }

    const path base = detail::normalize_mount_base(p);
    mkdir_impl(m_vfs_data->root, base);

    for(auto& i : stdfs::recursive_directory_iterator(dir))
    {
        if(stdfs::is_directory(i))
            continue;

        stdfs::path file_path = stdfs::absolute(i);
        std::u8string filename = stdfs::relative(file_path, dir).generic_u8string();
        mount_impl(
            m_vfs_data->root,
            base / std::string_view((const char*)filename.c_str(), filename.size()),
            overwrite,
            std::in_place_type<file_data::sys_file>,
            file_path
        );
    }
}

void virtual_file_system::mount_archive(
    path_view p, const std::filesystem::path& sys_path, bool overwrite
)
{
    // Validate the mount base before opening the archive.
    const path base = detail::normalize_mount_base(p);

    std::shared_ptr ar = std::make_shared<zip_archive>();
    ar->open(sys_path);

    // Validate every file entry name before mounting anything: rejecting an
    // unsafe entry must not leave the virtual file system partially mounted.
    if(ar->goto_first())
    {
        do
        {
            if(ar->current_is_dir())
                continue;

            auto entry = ar->open_current();
            std::string_view filename = entry.filename();

            if(!is_safe_archive_entry(filename)) [[unlikely]]
            {
                throw error(
                    vfs_err_msg(
                        path_view(filename),
                        " is not a safe archive entry name"
                    )
                );
            }
        } while(ar->goto_next());
    }

    mkdir_impl(m_vfs_data->root, base);

    if(!ar->goto_first())
        return; // Empty archive
    do
    {
        if(ar->current_is_dir())
            continue;

        auto entry = ar->open_current();
        std::string_view filename = entry.filename();

        mount_impl(
            m_vfs_data->root,
            base / filename,
            overwrite,
            std::in_place_type<file_data::archive_entry>,
            *ar,
            entry.offset()
        );
    } while(ar->goto_next());
}

bool virtual_file_system::exists(path_view p) const
{
    return find_impl(m_vfs_data->root, p) != nullptr;
}

bool virtual_file_system::is_directory(path_view p) const
{
    const auto* f = find_impl(m_vfs_data->root, p);
    if(!f)
        return false;
    return f->is_directory();
}

std::uint64_t virtual_file_system::file_size(path_view p) const
{
    const auto* f = find_impl(m_vfs_data->root, p);
    if(!f) [[unlikely]]
        throw error(vfs_err_msg(p, " is not found"));

    try
    {
        return f->file_size();
    }
    catch(const zip_archive::minizip_error& e)
    {
        throw error(
            vfs_err_msg(p, " has invalid archive metadata: ") + e.what()
        );
    }
}

bool virtual_file_system::remove(path_view p)
{
    if(p.empty() || !p.is_absolute()) [[unlikely]]
        return false;

    // Resolve "." and ".." before manipulating the tree. A path that
    // normalizes to the root directory (a separator-only path, or e.g.
    // "/a/..") removes every entry below the root, just like "/".
    const path normalized = detail::normalize_path(p);

    if(normalized == "/"_pv)
    {
        auto* root_dir = m_vfs_data->root.get_if<file_data::directory>();
        assert(root_dir);

        root_dir->children().clear();
        return true;
    }

    auto* parent = find_impl(m_vfs_data->root, normalized.view().parent_path());
    if(!parent || !parent->is_directory())
        return false;

    auto* parent_dir = parent->get_if<file_data::directory>();
    auto it = parent_dir->children().find(normalized.view().filename());
    if(it == parent_dir->children().end())
        return false;

    parent_dir->children().erase(it);
    return true;
}

std::unique_ptr<file_handle> virtual_file_system::fopen(
    path_view p,
    file_flag flags,
    bool convert_crlf
)
{
    if(flags == file_flag::unknown) [[unlikely]]
        throw std::invalid_argument(
            "lochfolk: fopen() requires file_flag::readable or "
            "file_flag::writable"
        );

    const auto* f = find_impl(m_vfs_data->root, p);
    if(!f)
        throw error(vfs_err_msg(p, " is not found"));
    if(f->is_directory())
        throw error(vfs_err_msg(p, " is a directory"));

    std::unique_ptr<file_handle> fh;
    try
    {
        fh = f->get_fh(flags);
    }
    catch(const zip_archive::minizip_error& e)
    {
        throw error(
            vfs_err_msg(p, " could not be read from its archive: ") +
            e.what()
        );
    }

    if(convert_crlf && fh->readable())
        fh = std::make_unique<fh_crlf>(std::move(fh));

    return fh;
}

ivfstream virtual_file_system::open(
    path_view p, std::ios_base::openmode mode
)
{
    if(mode & (std::ios_base::out | std::ios_base::app | std::ios_base::trunc))
        throw std::invalid_argument(
            "lochfolk: open() is read-only; use fopen() for writing"
        );

    const bool convert_crlf = !(mode & std::ios_base::binary);
    return ivfstream(fopen(p, file_flag::readable, false), convert_crlf);
}

std::string virtual_file_system::read_string(path_view p, bool convert_crlf)
{
    std::unique_ptr<file_handle> fh = fopen(
        p, file_flag::readable, convert_crlf
    );

    std::string result;
    result.reserve(static_cast<std::size_t>(fh->file_size()));

    std::array<std::byte, 4096> buf;
    for(;;)
    {
        const io_result n = fh->read(std::span(buf));
        if(n.is_npos())
            throw error(vfs_err_msg(p, " read failed"));

        const auto size = static_cast<std::size_t>(n.bytes_transferred());
        if(size == 0)
            break;

        result.append(
            reinterpret_cast<const char*>(buf.data()), size
        );
    }

    return result;
}

void virtual_file_system::list_files(std::ostream& os)
{
    list_files_impl(os, "/", m_vfs_data->root, 0);
}

access_context::access_context(access_context&& other) noexcept
    : m_vfs(other.m_vfs), m_current(std::move(other.m_current)) {}

access_context::access_context(const access_context&) = default;

access_context::access_context(virtual_file_system& vfs)
    : m_vfs(&vfs), m_current("/") {}

void access_context::current_path(path_view pv)
{
    m_current /= pv;
    m_current = m_current.lexically_normal();
}

path access_context::to_fullpath(path_view pv) const
{
    path result = m_current / pv;

    return result.lexically_normal();
}
} // namespace lochfolk
