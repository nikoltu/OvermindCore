#include "omc/platform/disk_room.hpp"
#include "omc/platform/file.hpp"
#include "omc/core/frame_prof.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace omc::platform {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(u8path(path), std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open: " + path);
    render::frame_prof_note("files.opened", 1.0);
    std::streamsize n = f.tellg();
    if (n < 0 || !f.seekg(0) || fs::is_directory(u8path(path)))
        throw std::runtime_error("read failed: " + path);
    std::vector<uint8_t> buf(static_cast<size_t>(n));
    if (n > 0 && !f.read(reinterpret_cast<char*>(buf.data()), n))
        throw std::runtime_error("read failed: " + path);
    return buf;
}

std::vector<uint8_t> read_file_at(const std::string& path, uint64_t offset,
                                  size_t count) {
    std::ifstream f(u8path(path), std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open: " + path);
    render::frame_prof_note("files.opened", 1.0);
    const std::streamoff total = f.tellg();
    if (total < 0 || offset > uint64_t(total) || count > uint64_t(total) - offset)
        throw std::runtime_error("short read: " + path);
    f.seekg(std::streamoff(offset));
    std::vector<uint8_t> buf(count);
    if (count > 0 &&
        !f.read(reinterpret_cast<char*>(buf.data()), std::streamsize(count)))
        throw std::runtime_error("short read: " + path);
    return buf;
}

bool replace_file(const std::string& path, const std::vector<uint8_t>& bytes) {
    const fs::path to = u8path(path);
    fs::path part = to;
    part += ".tmp";
    std::error_code ec;
    if (to.has_parent_path()) fs::create_directories(to.parent_path(), ec);
    bool good = false;
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        if (f && !bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        f.close();
        good = bool(f);
    }
    for (int attempt = 0; good && attempt < 5; ++attempt) {
        fs::rename(part, to, ec);
        if (!ec) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    fs::remove(part, ec);
    return false;
}

uint64_t file_size(const std::string& path) {
    std::error_code ec;
    auto n = fs::file_size(u8path(path), ec);
    if (ec) throw std::runtime_error("stat failed: " + path);
    return n;
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return fs::exists(u8path(path), ec);
}

std::vector<std::string> list_dir(const std::string& dir,
                                  const std::string& suffix) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(u8path(dir), ec)) {
        if (ec) break;
        if (!e.is_regular_file()) continue;
        std::string name = u8string(e.path().filename());
        if (suffix.empty() ||
            (name.size() >= suffix.size() &&
             name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0))
            out.push_back(u8string(e.path()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

static bool to_disk(std::FILE* f) {
    static const bool old = [] {
        const char* e = std::getenv("OMC_FILE_FLUSH_OLD");
        return e && *e && *e != '0';
    }();
    if (std::fflush(f) != 0) return false;
    if (old) return true;
#ifdef _WIN32
    return _commit(_fileno(f)) == 0;
#else
    return fsync(fileno(f)) == 0;
#endif
}

bool replace_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::path part = path;
    part += ".tmp";
#ifdef _WIN32
    std::FILE* f = _wfopen(part.c_str(), L"wb");
#else
    std::FILE* f = std::fopen(part.c_str(), "wb");
#endif
    if (!f) {
        note_unwritten(body.size());
        return false;
    }
    bool ok = std::fwrite(body.data(), 1, body.size(), f) == body.size() && to_disk(f);
    ok = std::fclose(f) == 0 && ok;
    std::error_code ec, ignored;
    if (ok) std::filesystem::rename(part, path, ec);
    if (ok && !ec) return true;
    note_unwritten(body.size());
    std::filesystem::remove(part, ignored);
    return false;
}

}
