#include "Core/ImageDecode.hpp"

#include "webp/decode.h"

#include <cstring>

namespace ModelDownloader {

    bool IsWebP(std::span<uint8_t const> b) {
        return b.size() >= 12 && std::memcmp(b.data(), "RIFF", 4) == 0 && std::memcmp(b.data() + 8, "WEBP", 4) == 0;
    }

    bool IsPngOrJpeg(std::span<uint8_t const> b) {
        static constexpr uint8_t png[] = {0x89, 'P', 'N', 'G'};
        if (b.size() >= 4 && std::memcmp(b.data(), png, 4) == 0)
            return true;
        return b.size() >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF;
    }

    bool IsGif(std::span<uint8_t const> b) {
        return b.size() >= 6 && (std::memcmp(b.data(), "GIF87a", 6) == 0 || std::memcmp(b.data(), "GIF89a", 6) == 0);
    }

    std::optional<DecodedImage> DecodeWebP(std::span<uint8_t const> bytes, int maxDimension) {
        if (!IsWebP(bytes))
            return std::nullopt;
        WebPBitstreamFeatures features;
        if (WebPGetFeatures(bytes.data(), bytes.size(), &features) != VP8_STATUS_OK)
            return std::nullopt;
        if (features.has_animation || features.width <= 0 || features.height <= 0 || features.width > maxDimension ||
            features.height > maxDimension)
            return std::nullopt;

        DecodedImage image;
        image.width = features.width;
        image.height = features.height;
        size_t stride = static_cast<size_t>(image.width) * 4;
        image.rgba.resize(stride * image.height);

        // Negative stride flips the image: Unity textures start at the bottom row.
        WebPDecoderConfig config;
        if (!WebPInitDecoderConfig(&config))
            return std::nullopt;
        config.output.colorspace = MODE_RGBA;
        config.output.is_external_memory = 1;
        config.output.u.RGBA.rgba = image.rgba.data();
        config.output.u.RGBA.stride = static_cast<int>(stride);
        config.output.u.RGBA.size = image.rgba.size();
        config.options.flip = 1;
        auto status = WebPDecode(bytes.data(), bytes.size(), &config);
        WebPFreeDecBuffer(&config.output);
        if (status != VP8_STATUS_OK)
            return std::nullopt;
        return image;
    }
}
