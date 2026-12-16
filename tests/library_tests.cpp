#include "library/library_import.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <thread>

namespace {

using namespace xpplayer;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

struct TempDirectory {
    fs::path path = fs::temp_directory_path() / ("xpplayer-library-" + std::to_string(std::random_device{}()));
    TempDirectory() { check(fs::create_directory(path), "create fixture directory"); }
    ~TempDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void makeWave(const fs::path& path) {
    // One second of uncompressed mono PCM at 8 kHz.
    const std::array<unsigned char, 44> header = {
        'R', 'I', 'F', 'F', 0x64, 0x1F, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1F, 0, 0,
        0x40, 0x1F, 0, 0, 1, 0, 8, 0, 'd', 'a', 't', 'a', 0x40, 0x1F, 0, 0
    };
    std::array<char, 8000> silence{};
    silence.fill(static_cast<char>(128));
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    out.write(silence.data(), static_cast<std::streamsize>(silence.size()));
    out.close();
    check(out.good(), "write WAV fixture");
}

ImportResult finish(LibraryImport& job) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto result = job.take()) return std::move(*result);
        std::this_thread::sleep_for(5ms);
    }
    throw std::runtime_error("import did not finish");
}

void run() {
    const TempDirectory temp;
    const auto folder = temp.path / "music";
    check(fs::create_directories(folder / "nested"), "create audio folder");
    const auto first = folder / "01.wav";
    const auto last = folder / "nested" / L"02-\u0442\u0440\u0435\u043a.wav";
    makeWave(first);
    makeWave(last);
    std::ofstream(folder / "ignore.txt") << "ignored";
    std::ofstream(folder / "nested" / "cover.png") << "sidecar path";
    const auto missing = folder / "missing.wav";
    LibraryImport job(temp.path / "Artwork");

    job.start({ImportMode::Append, {folder.wstring(), missing.wstring()}, {}});
    auto imported = finish(job);
    check(!imported.error && !imported.cancelled, "recursive import succeeds");
    check(imported.tracks.size() == 2 && imported.skipped == 1, "skip missing and unsupported files");
    check(imported.tracks[0].path == first.wstring() && imported.tracks[1].path == last.wstring(), "folder sorting and Unicode");
    check(imported.tracks[0].durationSeconds == 1 && imported.tracks[0].fileSize == 8044, "TagLib metadata and file size");
    check(imported.tracks[1].artworkPath == (last.parent_path() / "cover.png").wstring(), "sidecar artwork discovery");
    check(!job.active(), "consuming the result joins the importer");

    const auto session = temp.path / "last-session.m3u8";
    Track missingTrack;
    missingTrack.path = missing.wstring();
    auto tracks = imported.tracks;
    tracks.insert(tracks.begin(), missingTrack);
    check(!writePlaylist(session, tracks, SessionPosition{2, 0.5}), "write test session");
    job.start({ImportMode::Restore, {}, session});
    auto restored = finish(job);
    check(!restored.error && restored.tracks.size() == 2 && restored.skipped == 1, "restore available paths");
    check(restored.position.selected == 1 && restored.position.seconds == 0.5, "restore selection through skipped entry");

    job.start({ImportMode::Append, std::vector<std::wstring>(10000, first.wstring()), {}});
    job.cancel();
    check(finish(job).cancelled, "cancel background import");
    job.start({ImportMode::Append, {folder.wstring()}, {}});
    job.stop();
    check(!job.active() && !job.take(), "stop joins and discards unpublished results");
    job.start({ImportMode::Append, {first.wstring()}, {}});
    check(finish(job).tracks.size() == 1, "importer can start again after stop");
}

} // namespace

int main() {
    try {
        run();
        std::cout << "Windows library tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Windows library test: " << error.what() << '\n';
        return 1;
    }
}
