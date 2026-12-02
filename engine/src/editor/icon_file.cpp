// An icon file for Windows out of one picture. Scaled by stb_image_resize2 (of the stb package).
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <vector>

#include "poligon/core/image.h"
#include "poligon/editor/release.h"

#pragma warning(push, 0)
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>
#pragma warning(pop)

namespace poligon {

namespace {

void Put16(std::vector<std::uint8_t>& out, unsigned value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
}

void Put32(std::vector<std::uint8_t>& out, unsigned value) {
    Put16(out, value & 0xffff);
    Put16(out, value >> 16);
}

// The picture as a device independent bitmap of 32 bits, from the bottom row up, then the mask of one bit.
std::vector<std::uint8_t> MakeBitmap(const Image& image, int size) {
    const size_t side = static_cast<size_t>(size);
    std::vector<std::uint8_t> scaled(side * side * 4);
    stbir_resize_uint8_srgb(image.pixels.data(), image.width, image.height, 0, scaled.data(), size, size, 0, STBIR_RGBA);
    std::vector<std::uint8_t> out;
    Put32(out, 40);
    Put32(out, static_cast<unsigned>(size));
    Put32(out, static_cast<unsigned>(size) * 2);  // the picture and the mask
    Put16(out, 1);
    Put16(out, 32);
    for (int i = 0; i < 6; ++i) {
        Put32(out, 0);
    }
    for (size_t row = side; row-- > 0;) {
        for (size_t column = 0; column < side; ++column) {
            const std::uint8_t* pixel = &scaled[(row * side + column) * 4];
            for (const int channel : {2, 1, 0, 3}) {
                out.push_back(pixel[channel]);
            }
        }
    }
    // A row of the mask is whole four bytes. Empty: alpha is what hides.
    out.resize(out.size() + (side + 31) / 32 * 4 * side, 0);
    return out;
}

} // namespace

bool MakeIconFile(const std::string& picture, const std::string& icon, std::string& error) {
    Image image;
    if (!LoadImageFromFile(picture.c_str(), image, error)) {
        return false;
    }
    if (image.width != image.height) {
        // A picture not square is put in the middle of a square, the rest transparent.
        const int side = std::max(image.width, image.height);
        Image square = MakeSolidImage(side, side, 0, 0, 0, 0);
        const size_t left = static_cast<size_t>((side - image.width) / 2);
        const size_t top = static_cast<size_t>((side - image.height) / 2);
        const size_t row_bytes = static_cast<size_t>(image.width) * 4;
        for (size_t row = 0; row < static_cast<size_t>(image.height); ++row) {
            std::copy_n(&image.pixels[row * row_bytes], row_bytes, &square.pixels[((top + row) * static_cast<size_t>(side) + left) * 4]);
        }
        image = std::move(square);
    }
    const int sizes[] = {256, 64, 48, 32, 16};
    std::vector<std::uint8_t> header;
    Put16(header, 0);
    Put16(header, 1);
    Put16(header, static_cast<unsigned>(std::size(sizes)));
    std::vector<std::uint8_t> bitmaps;
    const unsigned first = static_cast<unsigned>(6 + 16 * std::size(sizes));
    for (const int size : sizes) {
        const std::vector<std::uint8_t> bitmap = MakeBitmap(image, size);
        Put16(header, size == 256 ? 0u : static_cast<unsigned>(size) * 0x101u);  // width and height; 0 is 256
        Put16(header, 0);
        Put16(header, 1);
        Put16(header, 32);
        Put32(header, static_cast<unsigned>(bitmap.size()));
        Put32(header, first + static_cast<unsigned>(bitmaps.size()));
        bitmaps.insert(bitmaps.end(), bitmap.begin(), bitmap.end());
    }
    std::ofstream file(icon, std::ios::binary);
    file.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    file.write(reinterpret_cast<const char*>(bitmaps.data()), static_cast<std::streamsize>(bitmaps.size()));
    if (!file) {
        error = "cannot write " + icon;
        return false;
    }
    return true;
}

} // namespace poligon
