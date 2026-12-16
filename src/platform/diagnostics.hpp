#pragma once

#include <filesystem>
#include <string_view>

namespace xpplayer {

class Diagnostics {
public:
    explicit Diagnostics(std::filesystem::path path);
    void write(std::wstring_view message) const noexcept;
    void code(std::wstring_view operation, unsigned long value) const noexcept;

private:
    std::filesystem::path path_;
};

} // namespace xpplayer
