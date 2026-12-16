#include "library/metadata_reader.hpp"
#include "storage/player_storage.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tag_c.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace xpplayer {
namespace {

struct FileDeleter {
    void operator()(TagLib_File* file) const noexcept {
        if (file) taglib_file_free(file);
    }
};

struct PropertyArrayDeleter {
    void operator()(char** values) const noexcept {
        if (values) taglib_property_free(values);
    }
};

struct ComplexPropertyDeleter {
    void operator()(TagLib_Complex_Property_Attribute*** values) const noexcept {
        if (values) taglib_complex_property_free(values);
    }
};

std::vector<std::wstring> propertyValues(const TagLib_File* file, const char* key) {
    std::unique_ptr<char*, PropertyArrayDeleter> values(taglib_property_get(file, key));
    std::vector<std::wstring> result;
    if (!values) return result;
    for (char** item = values.get(); *item; ++item) {
        auto text = fromUtf8(*item);
        if (!text.empty() && std::find(result.begin(), result.end(), text) == result.end()) {
            result.push_back(std::move(text));
        }
    }
    return result;
}

std::wstring firstValue(const TagLib_File* file, const char* key) {
    auto values = propertyValues(file, key);
    return values.empty() ? std::wstring{} : std::move(values.front());
}

int parseLeadingNumber(const std::wstring& value) {
    if (value.empty()) return 0;
    std::wstring digits;
    for (wchar_t ch : value) {
        if (ch >= L'0' && ch <= L'9') digits.push_back(ch);
        else if (!digits.empty()) break;
        else if (ch != L' ' && ch != L'\t') return 0;
    }
    if (digits.empty()) return 0;
    try {
        const auto parsed = std::stoul(digits);
        return parsed <= static_cast<unsigned long>(std::numeric_limits<int>::max())
            ? static_cast<int>(parsed) : 0;
    } catch (...) {
        return 0;
    }
}

void readArtwork(TagLib_File* file, EmbeddedArtwork& artwork) {
    std::unique_ptr<TagLib_Complex_Property_Attribute**, ComplexPropertyDeleter> pictures(
        taglib_complex_property_get(file, "PICTURE"));
    if (!pictures) return;

    TagLib_Complex_Property_Picture_Data selected{};
    TagLib_Complex_Property_Picture_Data first{};
    bool hasFirst = false;
    bool hasFrontCover = false;

    constexpr unsigned int kMaxArtworkBytes = 32u * 1024u * 1024u;
    for (std::size_t i = 0; pictures.get()[i] != nullptr; ++i) {
        TagLib_Complex_Property_Picture_Data picture{};
        auto* onePicture = pictures.get()[i];
        taglib_picture_from_complex_property(&onePicture, &picture);
        if (!picture.data || picture.size == 0 || picture.size > kMaxArtworkBytes) continue;
        if (!hasFirst) {
            first = picture;
            hasFirst = true;
        }
        if (picture.pictureType && std::strcmp(picture.pictureType, "Front Cover") == 0) {
            selected = picture;
            hasFrontCover = true;
            break;
        }
    }

    if (!hasFrontCover) {
        if (!hasFirst) return;
        selected = first;
    }

    artwork.data.assign(reinterpret_cast<const std::uint8_t*>(selected.data),
                              reinterpret_cast<const std::uint8_t*>(selected.data) + selected.size);
    if (selected.mimeType) artwork.mime = fromUtf8(selected.mimeType);
}

void setCodecFromPath(Track& track) {
    std::wstring ext = std::filesystem::path(track.path).extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
    if (ext == L".mp3") track.codec = L"MP3 audio file";
    else if (ext == L".m4a") track.codec = L"M4A container";
    else if (ext == L".mp4") track.codec = L"MP4 container";
    else if (ext == L".aac") track.codec = L"AAC audio file";
    else if (ext == L".flac") track.codec = L"FLAC audio file";
    else if (ext == L".wav") track.codec = L"WAV container";
    else if (ext == L".wma") track.codec = L"WMA audio file";
    else if (ext == L".ogg") track.codec = L"Ogg container";
    else if (ext == L".opus") track.codec = L"Opus audio file";
    else if (ext == L".aiff" || ext == L".aif") track.codec = L"AIFF container";
}

} // namespace

bool readTrackMetadata(Track& track, EmbeddedArtwork& artwork) {
    try {
        // TagLib's wchar_t C entry point preserves Unicode Windows paths.
        std::unique_ptr<TagLib_File, FileDeleter> file(taglib_file_new_wchar(track.path.c_str()));
        if (!file || !taglib_file_is_valid(file.get())) {
            if (track.title.empty()) track.title = fileTitle(track.path);
            setCodecFromPath(track);
            return false;
        }

        auto title = firstValue(file.get(), "TITLE");
        if (!title.empty()) track.title = std::move(title);

        track.artists = propertyValues(file.get(), "ARTIST");
        if (track.artists.empty()) track.artists = propertyValues(file.get(), "ARTISTS");
        track.albumArtists = propertyValues(file.get(), "ALBUMARTIST");
        if (track.albumArtists.empty()) track.albumArtists = propertyValues(file.get(), "ALBUM ARTIST");
        track.album = firstValue(file.get(), "ALBUM");
        track.genre = firstValue(file.get(), "GENRE");
        track.comment = firstValue(file.get(), "COMMENT");
        track.year = firstValue(file.get(), "DATE");
        if (track.year.empty()) track.year = firstValue(file.get(), "ORIGINALDATE");
        if (track.year.size() > 4) track.year.resize(4);
        track.trackNumber = parseLeadingNumber(firstValue(file.get(), "TRACKNUMBER"));
        track.discNumber = parseLeadingNumber(firstValue(file.get(), "DISCNUMBER"));

        if (const auto* audio = taglib_file_audioproperties(file.get())) {
            track.durationSeconds = static_cast<double>(taglib_audioproperties_length(audio));
            track.bitrateKbps = taglib_audioproperties_bitrate(audio);
            track.sampleRateHz = taglib_audioproperties_samplerate(audio);
            track.channels = taglib_audioproperties_channels(audio);
        }

        setCodecFromPath(track);
        readArtwork(file.get(), artwork);
        if (track.title.empty()) track.title = fileTitle(track.path);
        return true;
    } catch (const std::exception&) {
        if (track.title.empty()) track.title = fileTitle(track.path);
        setCodecFromPath(track);
        return false;
    }
}

} // namespace xpplayer
