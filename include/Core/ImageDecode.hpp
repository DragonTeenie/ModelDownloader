#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ModelDownloader {

    struct DecodedImage {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> rgba;  // width * height * 4, bottom row first (Unity layout)
    };

    bool IsWebP(std::span<uint8_t const> bytes);
    bool IsPngOrJpeg(std::span<uint8_t const> bytes);
    bool IsGif(std::span<uint8_t const> bytes);

    std::optional<DecodedImage> DecodeWebP(std::span<uint8_t const> bytes, int maxDimension = 2048);
}
