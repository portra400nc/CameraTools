// The DNG writer: a small image's file parsed back as a TIFF reader would, its tags, EXIF and pixels against literal values,
// its tiles decoded by a lossless JPEG decoder of the test's own, the headroom each brightness gets, and a 320x200 image for
// run.sh to hand to macOS's own raw decoder. Then the tone map's
// weights a DNG takes, and a DNG's way from EnhancementsDevelopDng to its file.
#include "../core/dng.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace enhancements;

namespace
{
    int failures = 0;

    void check(const char *name, bool ok)
    {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
        failures += ok ? 0 : 1;
    }

    uint32_t u16(const std::vector<uint8_t> &b, size_t at) { return b[at] | b[at + 1] << 8; }
    uint32_t u32(const std::vector<uint8_t> &b, size_t at) { return u16(b, at) | u16(b, at + 2) << 16; }

    // A tag's type, count and the bytes of its values, wherever they are stored.
    struct Tag
    {
        uint32_t type = 0, count = 0;
        std::vector<uint8_t> data;
    };

    struct Tiff
    {
        bool little_endian = false;
        std::vector<uint16_t> order;
        std::map<uint16_t, Tag> tags;
        uint32_t next_ifd = 1;
    };

    // The IFD at ifd, or the file's first.
    Tiff parse(const std::vector<uint8_t> &b, uint32_t ifd = 0)
    {
        Tiff t;
        t.little_endian = b.size() > 8 && b[0] == 'I' && b[1] == 'I' && u16(b, 2) == 42;
        if (!t.little_endian)
            return t;
        if (ifd == 0)
            ifd = u32(b, 4);
        const uint32_t count = u16(b, ifd);
        const uint32_t sizes[] = { 0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8 };  // by TIFF type, UNDEFINED (7) 1
        for (uint32_t i = 0; i < count; i++)
        {
            const size_t at = ifd + 2 + 12 * size_t(i);
            Tag tag { u16(b, at + 2), u32(b, at + 4), {} };
            const size_t bytes = size_t(tag.count) * sizes[tag.type];
            const size_t from = bytes <= 4 ? at + 8 : u32(b, at + 8);
            tag.data.assign(b.begin() + from, b.begin() + from + bytes);
            t.order.push_back(static_cast<uint16_t>(u16(b, at)));
            t.tags[t.order.back()] = tag;
        }
        t.next_ifd = u32(b, ifd + 2 + 12 * size_t(count));
        return t;
    }

    uint32_t value(const Tiff &t, uint16_t tag, size_t index = 0)
    {
        const Tag &v = t.tags.at(tag);
        return v.type == 3 ? u16(v.data, index * 2) : u32(v.data, index * 4);
    }

    // The first SubIFD, the raw image's.
    Tiff raw_of(const std::vector<uint8_t> &b) { return parse(b, value(parse(b), 330, 0)); }

    std::string text(const Tiff &t, uint16_t tag)
    {
        const Tag &v = t.tags.at(tag);
        return std::string(v.data.begin(), v.data.end());
    }

    int32_t numerator(const Tiff &t, uint16_t tag, size_t index = 0) { return static_cast<int32_t>(u32(t.tags.at(tag).data, index * 8)); }
    uint32_t denominator(const Tiff &t, uint16_t tag, size_t index = 0) { return u32(t.tags.at(tag).data, index * 8 + 4); }

    float float_at(const Tiff &t, uint16_t tag, size_t index)
    {
        const uint32_t bits = u32(t.tags.at(tag).data, index * 4);
        float v;
        std::memcpy(&v, &bits, sizeof v);
        return v;
    }

    // A lossless JPEG stream back to its samples, as T.81's decoder reads it: SOF3, DHT and SOS, then each sample's category
    // code, its extra bits and the predictor 1 sum, modulo 2^16. Empty when a marker is not where this writer puts it.
    std::vector<uint16_t> decode_lossless_jpeg(const uint8_t *b, size_t size, uint32_t &width, uint32_t &height)
    {
        size_t at = 2;
        std::vector<std::pair<uint32_t, uint32_t>> codes;     // (length, code) of each value in HUFFVAL order
        std::vector<uint8_t> values;
        while (at + 4 <= size && b[at] == 0xFF && b[at + 1] != 0xDA)
        {
            const uint32_t length = uint32_t(b[at + 2]) << 8 | b[at + 3];
            if (b[at + 1] == 0xC3)
            {
                height = uint32_t(b[at + 5]) << 8 | b[at + 6];
                width = uint32_t(b[at + 7]) << 8 | b[at + 8];
            }
            if (b[at + 1] == 0xC4)
            {
                uint32_t code = 0, total = 0;
                for (uint32_t len = 1; len <= 16; len++, code <<= 1)
                    for (uint32_t i = 0; i < b[at + 4 + len]; i++, code++, total++)
                        codes.emplace_back(len, code);
                values.assign(b + at + 21, b + at + 21 + total);
            }
            at += 2 + length;
        }
        if (at + 4 > size || values.empty())
            return {};
        at += 2 + (uint32_t(b[at + 2]) << 8 | b[at + 3]);
        std::vector<uint8_t> bits;
        for (; at + 1 < size && !(b[at] == 0xFF && b[at + 1] == 0xD9); at++)
        {
            for (int k = 7; k >= 0; k--)
                bits.push_back((b[at] >> k) & 1);
            if (b[at] == 0xFF)
                at++;
        }
        std::vector<uint16_t> out(size_t(width) * height * 3);
        size_t pos = 0;
        const auto read = [&](uint32_t n)
        {
            uint32_t v = 0;
            for (uint32_t i = 0; i < n && pos < bits.size(); i++)
                v = v << 1 | bits[pos++];
            return v;
        };
        for (size_t i = 0; i < out.size(); i++)
        {
            uint32_t code = 0, len = 0;
            int category = -1;
            while (category < 0 && len < 16)
            {
                code = code << 1 | read(1);
                len++;
                for (size_t c = 0; c < codes.size(); c++)
                    if (codes[c] == std::pair(len, code))
                        category = values[c];
            }
            if (category < 0)
                return {};
            int difference = 32768;
            if (category < 16)
            {
                const int v = category == 0 ? 0 : int(read(category));
                difference = category == 0 ? 0 : v >= 1 << (category - 1) ? v : v - (1 << category) + 1;
            }
            const size_t x = (i / 3) % width;
            const int predicted = x > 0 ? out[i - 3] : i >= size_t(width) * 3 ? out[i - size_t(width) * 3] : 32768;
            out[i] = static_cast<uint16_t>((predicted + difference) & 0xFFFF);
        }
        return out;
    }

    // The file's samples, red, green and blue of each pixel, top row first, from its tiles.
    std::vector<uint32_t> samples(const std::vector<uint8_t> &b, const Tiff &t)
    {
        const uint32_t width = value(t, 256), height = value(t, 257), tile = value(t, 322), across = (width + tile - 1) / tile;
        std::vector<uint32_t> out(size_t(width) * height * 3);
        for (size_t i = 0; i < t.tags.at(324).count; i++)
        {
            uint32_t w = 0, h = 0;
            const std::vector<uint16_t> pixels = decode_lossless_jpeg(b.data() + value(t, 324, i), value(t, 325, i), w, h);
            if (pixels.empty() || w != tile || h != tile)
                return {};
            const uint32_t x0 = uint32_t(i % across) * tile, y0 = uint32_t(i / across) * tile;
            for (uint32_t y = y0; y < std::min(y0 + tile, height); y++)
                for (uint32_t x = x0; x < std::min(x0 + tile, width); x++)
                    for (uint32_t k = 0; k < 3; k++)
                        out[(size_t(y) * width + x) * 3 + k] = pixels[(size_t(y - y0) * tile + (x - x0)) * 3 + k];
        }
        return out;
    }

    // The baseline exposure, as numerator and denominator, and the tone curve's point at x = 1/4 an image of one bright
    // pixel gets.
    std::array<double, 3> profile_of(float largest)
    {
        const float pixels[] = { largest, 0.1f, 0.0f, 0.2f, 0.3f, 0.4f };
        const Tiff t = parse(encode_dng({ pixels, 2, 1 }));
        return { double(numerator(t, 50730)), double(denominator(t, 50730)), float_at(t, 50940, 2 * 128 + 1) };
    }

    double game_tone(double x)
    {
        return std::min(1.0, x * (1.36 * x + 0.047) / (x * (0.93 * x + 0.56) + 0.14));
    }
}

int main(int argc, char **argv)
{
    check("the headroom is the smallest power of two at or above the brightest channel, from 1 to 16",
        dng_headroom(0) == 1 && dng_headroom(0.7f) == 1 && dng_headroom(1) == 1 && dng_headroom(1.01f) == 2 && dng_headroom(3.2f) == 4
        && dng_headroom(4) == 4 && dng_headroom(9.75f) == 16 && dng_headroom(40) == 16 && dng_headroom(NAN) == 1);
    check("Adobe Standard's exposure offset is log2 of the headroom minus 1: -1 at 1, 0 at 2, +3 at 16",
        dng_adobe_standard_exposure(1) == -1 && dng_adobe_standard_exposure(2) == 0 && dng_adobe_standard_exposure(16) == 3);
    {
        const auto near = [](const std::array<double, 3> &a, const std::array<double, 3> &b) {
            return std::fabs(a[0] - b[0]) < 1e-5 && std::fabs(a[1] - b[1]) < 1e-5 && std::fabs(a[2] - b[2]) < 1e-5;
        };
        check("Standard shows the game's curve of each channel, white from about 1.422 on",
            near(dng_shown(DngLook::standard, { 0.25, 1, 4 }), { game_tone(0.25), game_tone(1), 1 }));
        // Blender 4's AgX as three.js has it, computed with numpy on 2026-12-08: mid gray 0.18 shows as 0.2145, 16 nearly white,
        // a bright orange 4, 0.2, 0.05 goes towards white and Punchy deepens it.
        check("AgX shows mid gray 0.18 as 0.2145, 1 as 0.590, 16 as 0.995 and a bright orange paler",
            near(dng_shown(DngLook::agx, { 0.18, 0.18, 0.18 }), { 0.214549, 0.214502, 0.214499 })
            && near(dng_shown(DngLook::agx, { 1, 1, 1 }), { 0.590229, 0.590136, 0.590102 })
            && near(dng_shown(DngLook::agx, { 16, 16, 16 }), { 0.995212, 0.995098, 0.995009 })
            && near(dng_shown(DngLook::agx, { 4, 0.2, 0.05 }), { 1, 0.442128, 0.31182 }));
        check("AgX Punchy shows mid gray 0.18 as 0.125, and the orange and a sky blue more saturated",
            near(dng_shown(DngLook::agx_punchy, { 0.18, 0.18, 0.18 }), { 0.125188, 0.125148, 0.125156 })
            && near(dng_shown(DngLook::agx_punchy, { 4, 0.2, 0.05 }), { 1, 0.276244, 0.127266 })
            && near(dng_shown(DngLook::agx_punchy, { 0.02, 0.3, 0.9 }), { 0, 0.256305, 0.664494 }));
        bool rises = true;
        for (const DngLook look : { DngLook::standard, DngLook::agx, DngLook::agx_punchy })
        {
            const std::vector<std::pair<float, float>> curve = dng_tone_curve(4, look);
            for (size_t i = 1; i < curve.size(); i++)
                rises &= curve[i].first > curve[i - 1].first && curve[i].second >= curve[i - 1].second;
            rises &= curve.size() == 257 && curve.front().second == 0;
        }
        const std::vector<std::pair<float, float>> agx_curve = dng_tone_curve(4, DngLook::agx);
        check("every look's curve rises from 0, and AgX's at x = 1/16 and a headroom of 4 is its gray of 0.25",
            rises && agx_curve[64].first == 0.0625f && std::fabs(agx_curve[64].second - dng_shown(DngLook::agx, { 0.25, 0.25, 0.25 })[1]) < 1e-6);
    }
    {
        // The file's 1 is the headroom: 1/4 of it is the scene's 0.25 at a headroom of 1, 1 at 4 and 4 at 16, which the game shows as white.
        const auto dim = profile_of(0.7f), mid = profile_of(3.2f), bright = profile_of(40);
        check("BaselineExposure is 0/1 at any headroom, and the curve is the game's of the headroom times the file's value",
            dim[0] == 0 && dim[1] == 1 && mid[0] == 0 && bright[0] == 0 && std::fabs(dim[2] - game_tone(0.25)) < 1e-6
            && std::fabs(mid[2] - game_tone(1)) < 1e-6 && bright[2] == 1);
    }

    {
        // Two rows of two RGBA pixels, stored as the game stores them, rows running up the screen. The top row seen is
        // the second stored. Its brightest finite channel, 4, makes the headroom 4, and the alpha of 9 counts for nothing.
        const float stored[] = {
            0.5f, 1.0f, 2.0f, 9.0f,     3.2f, 0.25f, 0.0f, 9.0f,       // bottom row
            1.0f, 2.0f, 4.0f, 9.0f,     -1.0f, NAN, INFINITY, 9.0f,    // top row
        };
        const std::vector<uint8_t> file = encode_dng({ stored, 2, 2, 4, true });
        const Tiff t = parse(file);
        const Tiff raw = parse(file, value(t, 330, 0)), preview = parse(file, value(t, 330, 1));
        check("the file is a little-endian TIFF of one IFD with two SubIFDs", t.little_endian && t.next_ifd == 0 && t.tags.at(330).count == 2
            && raw.next_ifd == 0 && preview.next_ifd == 0);
        const std::vector<uint16_t> expected_order = { 254, 256, 257, 258, 259, 262, 271, 272, 273, 274, 277, 278, 279, 284, 330, 34665,
            50706, 50707, 50708, 50721, 50728, 50730, 50778, 50933, 50936, 50940, 50941, 50981, 50982, 51108 };
        check("IFD0's 30 tags come in ascending order", t.order == expected_order);
        check("the raw SubIFD's 14 tags and the preview's 13 come in ascending order",
            raw.order == std::vector<uint16_t> { 254, 256, 257, 258, 259, 262, 277, 284, 322, 323, 324, 325, 339, 50717 }
            && preview.order == std::vector<uint16_t> { 254, 256, 257, 258, 259, 262, 273, 277, 278, 279, 284, 530, 50970 });
        check("the raw image is 2x2 LinearRaw, lossless JPEG, three 16-bit unsigned samples side by side, in one tile of 256x256",
            value(raw, 254) == 0 && value(raw, 256) == 2 && value(raw, 257) == 2 && value(raw, 258, 0) == 16 && value(raw, 258, 1) == 16
            && value(raw, 258, 2) == 16 && value(raw, 259) == 7 && value(raw, 262) == 34892 && value(t, 274) == 1 && value(raw, 277) == 3
            && value(raw, 284) == 1 && value(raw, 322) == 256 && value(raw, 323) == 256 && raw.tags.at(324).count == 1 && raw.tags.at(325).count == 1
            && value(raw, 339, 0) == 1 && value(raw, 339, 1) == 1 && value(raw, 339, 2) == 1 && value(raw, 50717) == 65535);
        check("its tile ends the file, and is a lossless JPEG stream from SOI to EOI", value(raw, 324) + value(raw, 325) == file.size()
            && file[value(raw, 324)] == 0xFF && file[value(raw, 324) + 1] == 0xD8 && file[value(raw, 324) + 2] == 0xFF && file[value(raw, 324) + 3] == 0xC3
            && file[file.size() - 2] == 0xFF && file[file.size() - 1] == 0xD9);
        // The game's curve of 4 times each sample over 65535, sRGB-encoded: 1 -> 239, 2 -> 255, 0.5 -> 197, 0.25 -> 146.
        const std::vector<uint8_t> shown = { 239, 255, 255, 0, 0, 255, 197, 239, 255, 255, 146, 0 };
        check("IFD0 is the thumbnail, the 2x2 picture as the game shows it in uncompressed 8-bit RGB",
            value(t, 254) == 1 && value(t, 256) == 2 && value(t, 257) == 2 && value(t, 258, 0) == 8 && value(t, 258, 2) == 8 && value(t, 259) == 1
            && value(t, 262) == 2 && value(t, 277) == 3 && value(t, 278) == 2 && value(t, 279) == 12 && value(t, 284) == 1
            && std::vector<uint8_t>(file.begin() + value(t, 273), file.begin() + value(t, 273) + 12) == shown);
        const size_t jpeg = value(preview, 273), jpeg_size = value(preview, 279);
        size_t sof = jpeg + 2;
        while (sof + 9 < jpeg + jpeg_size && !(file[sof] == 0xFF && file[sof + 1] == 0xC0))
            sof += 2 + (size_t(file[sof + 2]) << 8 | file[sof + 3]);
        check("the preview is a 2x2 baseline JPEG in YCbCr 4:2:0, sRGB, from SOI to EOI",
            value(preview, 254) == 1 && value(preview, 256) == 2 && value(preview, 257) == 2 && value(preview, 258, 0) == 8 && value(preview, 259) == 7
            && value(preview, 262) == 6 && value(preview, 277) == 3 && value(preview, 278) == 2 && value(preview, 284) == 1
            && value(preview, 530, 0) == 2 && value(preview, 530, 1) == 2 && value(preview, 50970) == 2
            && file[jpeg] == 0xFF && file[jpeg + 1] == 0xD8 && file[jpeg + jpeg_size - 2] == 0xFF && file[jpeg + jpeg_size - 1] == 0xD9
            && sof + 9 < jpeg + jpeg_size && file[sof + 5] == 0 && file[sof + 6] == 2 && file[sof + 7] == 0 && file[sof + 8] == 2 && file[sof + 9] == 3);
        const Tiff exif = parse(file, value(t, 34665));
        check("with no camera given, its EXIF IFD holds only ExifVersion 0231", exif.order == std::vector<uint16_t> { 36864 }
            && exif.tags.at(36864).type == 7 && text(exif, 36864) == "0231" && exif.next_ifd == 0);
        check("it names CameraTools as the make and Genshin Impact as the model and the unique camera model",
            text(t, 271) == std::string("CameraTools", 12) && text(t, 272) == std::string("Genshin Impact", 15) && text(t, 50708) == std::string("Genshin Impact", 15));
        check("it is DNG 1.4.0.0, readable as 1.4.0.0", t.tags.at(50706).data == std::vector<uint8_t> { 1, 4, 0, 0 }
            && t.tags.at(50707).data == std::vector<uint8_t> { 1, 4, 0, 0 } && t.tags.at(50706).type == 1);
        const int32_t matrix[] = { 3240454, -1537138, -498531, -969266, 1876011, 41556, 55643, -204026, 1057225 };
        bool matrix_ok = t.tags.at(50721).type == 10 && t.tags.at(50721).count == 9;
        for (size_t i = 0; i < 9; i++)
            matrix_ok &= numerator(t, 50721, i) == matrix[i] && denominator(t, 50721, i) == 1000000;
        check("ColorMatrix1 is XYZ (D65) to linear Rec. 709 in millionths, as shot under D65 with a neutral of 1, 1, 1", matrix_ok && value(t, 50778) == 21
            && numerator(t, 50728, 0) == 1 && denominator(t, 50728, 0) == 1 && numerator(t, 50728, 2) == 1 && denominator(t, 50728, 2) == 1);
        check("BaselineExposure is 0/1", t.tags.at(50730).type == 10 && numerator(t, 50730) == 0 && denominator(t, 50730) == 1);
        check("the profile's look table is 36 hues by 16 saturations by 32 sRGB-encoded values of three floats",
            value(t, 50981, 0) == 36 && value(t, 50981, 1) == 16 && value(t, 50981, 2) == 32 && t.tags.at(50982).type == 11
            && t.tags.at(50982).count == 36 * 16 * 32 * 3 && value(t, 51108) == 1);
        // Each extra profile is a .dcp file's bytes: "IIRC", then offsets from its own start. Read as a TIFF with 42 for RC.
        const auto extra_profile = [&file](uint32_t at, bool &magic) {
            std::vector<uint8_t> dcp(file.begin() + at, file.end());
            magic = dcp[0] == 'I' && dcp[1] == 'I' && dcp[2] == 'R' && dcp[3] == 'C';
            dcp[2] = 42;
            dcp[3] = 0;
            return parse(dcp);
        };
        const auto same_matrix = [&matrix](const Tiff &profile) {
            bool same = profile.tags.count(50721) && profile.tags.at(50721).count == 9;
            for (size_t i = 0; same && i < 9; i++)
                same &= numerator(profile, 50721, i) == matrix[i] && denominator(profile, 50721, i) == 1000000;
            return same;
        };
        bool dcp_magic = false;
        const Tiff extra = extra_profile(value(t, 50933, 0), dcp_magic);
        check("its first of three extra profiles is Adobe Standard: the same color matrix under D65, no curve or look table, free to "
              "copy, and at a headroom of 4 a BaselineExposureOffset of +1/1",
            t.tags.at(50933).count == 3 && dcp_magic && extra.next_ifd == 0
            && extra.order == std::vector<uint16_t> { 50721, 50778, 50936, 50941, 51109 } && same_matrix(extra) && value(extra, 50778) == 21
            && text(extra, 50936) == std::string("Adobe Standard", 15) && value(extra, 50941) == 0
            && extra.tags.at(51109).type == 10 && numerator(extra, 51109) == 1 && denominator(extra, 51109) == 1);
        for (const auto &[index, name, look] : { std::make_tuple(1, std::string("CameraTools AgX", 16), DngLook::agx),
                 std::make_tuple(2, std::string("CameraTools AgX Punchy", 23), DngLook::agx_punchy) })
        {
            bool magic = false;
            const Tiff profile = extra_profile(value(t, 50933, index), magic);
            const std::vector<std::pair<float, float>> curve = dng_tone_curve(4, look);
            const std::vector<float> table = dng_look_table(4, look);
            bool curve_same = profile.tags.count(50940) && profile.tags.at(50940).count == 514, table_same = profile.tags.count(50982)
                && profile.tags.at(50982).count == table.size();
            for (size_t i = 0; curve_same && i < curve.size(); i++)
                curve_same &= float_at(profile, 50940, 2 * i) == curve[i].first && float_at(profile, 50940, 2 * i + 1) == curve[i].second;
            for (size_t i = 0; table_same && i < table.size(); i++)
                table_same &= float_at(profile, 50982, i) == table[i];
            const std::string said = "extra profile " + std::to_string(index + 1) + " is " + name.c_str()
                + ": the same color matrix under D65, its look's curve and 36x16x32 look table at the headroom, 4, free to copy";
            check(said.c_str(), magic && profile.next_ifd == 0
                && profile.order == std::vector<uint16_t> { 50721, 50778, 50936, 50940, 50941, 50981, 50982, 51108 } && same_matrix(profile)
                && value(profile, 50778) == 21 && text(profile, 50936) == name && value(profile, 50941) == 0 && curve_same && table_same
                && value(profile, 50981, 0) == 36 && value(profile, 50981, 1) == 16 && value(profile, 50981, 2) == 32 && value(profile, 51108) == 1);
        }
        check("the profile is CameraTools Standard, free to copy", text(t, 50936) == std::string("CameraTools Standard", 21) && value(t, 50941) == 0);
        const Tag &curve = t.tags.at(50940);
        const double x = 0.0625 * 4;
        check("its tone curve is 257 pairs of floats from (0, 0) to (1, 1), at x = (i / 256)^2, the game's curve of the headroom, 4, times x",
            curve.type == 11 && curve.count == 514 && float_at(t, 50940, 0) == 0 && float_at(t, 50940, 1) == 0 && float_at(t, 50940, 512) == 1
            && float_at(t, 50940, 513) == 1 && float_at(t, 50940, 2 * 64) == 0.0625f
            && std::fabs(float_at(t, 50940, 2 * 64 + 1) - game_tone(x)) < 1e-6);
        // v / 4 * 65535, rounded: 1 -> 16384 (16383.75), 2 -> 32768 (32767.5), 4 -> 65535; -1, NaN and 0 -> 0; infinity -> 65535.
        const std::vector<uint32_t> expected = {
            16384, 32768, 65535,    0, 0, 65535,            // top row as seen: the second stored
            8192, 16384, 32768,     52428, 4096, 0,         // 0.5, 1, 2; 3.2 (52428.0), 0.25 (4095.94), 0
        };
        check("the samples are each channel over the headroom times 65535, rounded, top row first, with alpha left out and nothing not finite or "
              "below 0 above 0", samples(file, raw) == expected);
    }
    {
        const float one[] = { 0.5f, 0.5f, 0.5f };
        const std::vector<uint8_t> file = encode_dng({ one, 1, 1 }, { 85.0f, 1.4f, 2.35f, "2026:10:29 11:30:00" });
        const Tiff exif = parse(file, value(parse(file), 34665));
        check("the EXIF IFD holds FNumber, ExifVersion, DateTimeOriginal, SubjectDistance, FocalLength and FocalLengthIn35mmFilm in tag order",
            exif.order == std::vector<uint16_t> { 33437, 36864, 36867, 37382, 37386, 41989 });
        check("f/1.4 in hundredths, 2.35 m in centimeters, 85 mm in tenths and as 85 in 35 mm film, and the date as given",
            numerator(exif, 33437) == 140 && denominator(exif, 33437) == 100 && numerator(exif, 37382) == 235 && denominator(exif, 37382) == 100
            && numerator(exif, 37386) == 850 && denominator(exif, 37386) == 10 && value(exif, 41989) == 85
            && text(exif, 36867) == std::string("2026:10:29 11:30:00", 20));
        const std::vector<uint8_t> lens = encode_dng({ one, 1, 1 }, { 24.4f, 0, 0, "" });
        const Tiff lens_only = parse(lens, value(parse(lens), 34665));
        check("a shot without depth of field or a date gives its focal length alone, 24.4 mm as 244/10 and 24",
            lens_only.order == std::vector<uint16_t> { 36864, 37386, 41989 } && numerator(lens_only, 37386) == 244 && value(lens_only, 41989) == 24);
        check("a shot with no shutter time and no ISO has neither ExposureTime nor ISOSpeedRatings",
            !exif.tags.count(33434) && !exif.tags.count(34855) && !lens_only.tags.count(33434) && !lens_only.tags.count(34855));
        DngExif eighth { 35, 0, 0, "" };
        eighth.exposure_time_s = 0.125f;
        eighth.iso = 400;
        const std::vector<uint8_t> short_file = encode_dng({ one, 1, 1 }, eighth);
        const Tiff short_exif = parse(short_file, value(parse(short_file), 34665));
        check("a 1/8 s exposure at ISO 400 writes ExposureTime 1/8 first and ISOSpeedRatings 400 as a SHORT, in tag order",
            short_exif.order == std::vector<uint16_t> { 33434, 34855, 36864, 37386, 41989 } && short_exif.tags.at(33434).type == 5
            && numerator(short_exif, 33434) == 1 && denominator(short_exif, 33434) == 8 && short_exif.tags.at(34855).type == 3
            && value(short_exif, 34855) == 400);
        DngExif four { 85.0f, 1.4f, 2.35f, "2026:10:29 11:30:00" };
        four.exposure_time_s = 4;
        four.iso = 100;
        const std::vector<uint8_t> long_file = encode_dng({ one, 1, 1 }, four);
        const Tiff long_exif = parse(long_file, value(parse(long_file), 34665));
        check("a 4 s exposure writes ExposureTime 4/1, before FNumber, with ISO 100 after it",
            long_exif.order == std::vector<uint16_t> { 33434, 33437, 34855, 36864, 36867, 37382, 37386, 41989 }
            && numerator(long_exif, 33434) == 4 && denominator(long_exif, 33434) == 1 && value(long_exif, 34855) == 100);
    }
    {
        // Every category, the largest jumps both ways included: 0 after the start's 32768 is a difference of -32768, the one
        // category with no extra bits, and 65535 after 0 wraps to -1.
        std::vector<uint16_t> tile(size_t(kDngTile) * kDngTile * 3);
        uint32_t seed = 12345;
        for (size_t i = 0; i < tile.size(); i++)
        {
            seed = seed * 1103515245u + 12345u;
            tile[i] = static_cast<uint16_t>(i < 3 ? 0 : i % 7 == 0 ? 65535 : i % 5 == 0 ? (seed >> 8) : (i * 37) & 0xFFFF);
        }
        uint32_t w = 0, h = 0;
        const std::vector<uint8_t> stream = dng_lossless_jpeg(tile.data(), kDngTile, kDngTile);
        check("a tile of every kind of jump decodes back exactly, as 256x256", decode_lossless_jpeg(stream.data(), stream.size(), w, h) == tile
            && w == 256 && h == 256);
        const std::vector<uint16_t> flat(size_t(kDngTile) * kDngTile * 3, 1000);
        const std::vector<uint8_t> small = dng_lossless_jpeg(flat.data(), kDngTile, kDngTile);
        check("a flat tile, one category after its first samples, decodes back at about a bit a sample, under 25 KB",
            decode_lossless_jpeg(small.data(), small.size(), w, h) == flat && small.size() < 25 * 1024);
    }
    {
        // 300x260: four tiles, the right and bottom ones mostly padding.
        const uint32_t width = 300, height = 260;
        std::vector<float> rgb(size_t(width) * height * 3);
        for (size_t i = 0; i < rgb.size(); i++)
            rgb[i] = float((i * 7919) % 1000) / 1000.0f;
        const std::vector<uint8_t> file = encode_dng({ rgb.data(), width, height });
        const Tiff t = raw_of(file), thumbnail = parse(file), preview = parse(file, value(thumbnail, 330, 1));
        const std::vector<uint32_t> got = samples(file, t);
        bool same = got.size() == rgb.size();
        for (size_t i = 0; same && i < rgb.size(); i++)
            same = got[i] == uint32_t(double(rgb[i]) * 65535.0 + 0.5);
        check("a 300x260 picture takes 2x2 tiles, and every pixel comes back from them", t.tags.at(324).count == 4 && same);
        check("its thumbnail is 256x222 and its preview 300x260", value(thumbnail, 256) == 256 && value(thumbnail, 257) == 222
            && value(thumbnail, 279) == 256 * 222 * 3 && value(preview, 256) == 300 && value(preview, 257) == 260);
    }
    {
        const float bright[] = { 40.0f, 16.0f, 8.0f };
        const Tiff t = raw_of(encode_dng({ bright, 1, 1 }));
        check("a channel of 40 clips at the largest headroom, 16, which a channel of 16 fills and one of 8 halves",
            samples(encode_dng({ bright, 1, 1 }), t) == std::vector<uint32_t> { 65535, 65535, 32768 });
    }
    {
        // Adobe's raw processing at the look table's nodes, as the DNG SDK's reference code does it: the node's color in
        // ProPhoto linear HSV, the node's change, the tone curve on the largest and smallest channel and the middle at its
        // share, back to Rec. 709. The table scales the sRGB-encoded value, as the SDK's RefBaselineHueSatMap does. The
        // game applies its curve to each Rec. 709 channel of the scene, the file's value times the headroom. At a headroom
        // of 1 a sky blue, a leaf green, a skin tone, a saturated red and a dim violet, all colors the game can show: past
        // Rec. 709 the game clips a channel at 0 and Adobe cannot. At 16 a sky whose blue the game clips, as it paled in
        // the Lightroom shot of 2026-11-27, a red wall, a gold, a skin tone and a shadow. The AgX looks at the same nodes,
        // where each look shows what dng_shown does.
        using Nodes = std::vector<std::array<uint32_t, 3>>;
        const Nodes dim = { { 20, 10, 26 }, { 11, 10, 22 }, { 1, 6, 28 }, { 0, 15, 24 }, { 26, 12, 12 } };
        const Nodes bright = { { 21, 12, 10 }, { 21, 9, 12 }, { 35, 10, 9 }, { 2, 9, 8 }, { 1, 5, 7 }, { 30, 4, 3 } };
        for (const auto &[profile, headroom_at, nodes] : std::vector<std::tuple<DngLook, float, Nodes>> {
            { DngLook::standard, 1.0f, dim }, { DngLook::standard, 16.0f, bright }, { DngLook::agx, 1.0f, dim }, { DngLook::agx, 16.0f, bright },
            { DngLook::agx_punchy, 1.0f, dim }, { DngLook::agx_punchy, 16.0f, bright } })
        {
        const float headroom = headroom_at;
        const DngLook shown_by = profile;
        const std::vector<float> look = dng_look_table(headroom, shown_by);
        using V = std::array<double, 3>;
        const double m[3][3] = { { 0.5293, 0.3300, 0.1407 }, { 0.0984, 0.8734, 0.0282 }, { 0.0169, 0.1176, 0.8655 } };   // Rec. 709 to ProPhoto
        const auto tone = [headroom, shown_by](double x) { return dng_shown(shown_by, { x * headroom, x * headroom, x * headroom })[1]; };
        const auto encode = [](double v) { return v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055; };
        const auto decode = [](double e) { return e <= 0.04045 ? e / 12.92 : std::pow((e + 0.055) / 1.055, 2.4); };
        const auto hsv = [](const V &c) {
            const double hi = std::max({ c[0], c[1], c[2] }), lo = std::min({ c[0], c[1], c[2] }), d = hi - lo;
            double h = d <= 0 ? 0 : c[0] == hi ? (c[1] - c[2]) / d : c[1] == hi ? 2 + (c[2] - c[0]) / d : 4 + (c[0] - c[1]) / d;
            return V { h < 0 ? h + 6 : h, hi > 0 ? d / hi : 0, hi };
        };
        const auto rgb = [](double h, double s, double v) {
            h = std::fmod(std::fmod(h, 6) + 6, 6);
            const int i = std::min(int(h), 5);
            const double f = h - i, p = v * (1 - s), q = v * (1 - s * f), u = v * (1 - s * (1 - f));
            const V all[6] = { { v, u, p }, { q, v, p }, { p, v, u }, { p, q, v }, { u, p, v }, { v, p, q } };
            return all[i];
        };
        double worst = 0;
        // (hue index, saturation index, value index) of each node checked.
        for (const auto &[hi, si, vi] : nodes)
        {
            const double v = decode(vi / 31.0);
            const V p = rgb(hi / 6.0, si / 15.0, v);
            const float *n = &look[((size_t(vi) * 36 + hi) * 16 + si) * 3];
            const V h2 = hsv(p);
            V q = rgb(h2[0] + n[0] / 60.0, std::min(h2[1] * n[1], 1.0), decode(std::clamp(encode(h2[2]) * n[2], 0.0, 1.0)));
            std::array<int, 3> o = { 0, 1, 2 };
            std::sort(o.begin(), o.end(), [&q](int a, int b) { return q[a] < q[b]; });
            V toned {};
            toned[o[0]] = tone(q[o[0]]);
            toned[o[2]] = tone(q[o[2]]);
            toned[o[1]] = q[o[2]] > q[o[0]] ? toned[o[0]] + (toned[o[2]] - toned[o[0]]) * (q[o[1]] - q[o[0]]) / (q[o[2]] - q[o[0]]) : toned[o[0]];
            // Back to Rec. 709 by solving the ProPhoto matrix, and the scene's color in Rec. 709.
            const auto solve = [&m](const V &b) {
                const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
                V x {};
                for (int k = 0; k < 3; k++)
                {
                    double c[3][3];
                    for (int r = 0; r < 3; r++)
                        for (int col = 0; col < 3; col++)
                            c[r][col] = col == k ? b[r] : m[r][col];
                    x[k] = (c[0][0] * (c[1][1] * c[2][2] - c[1][2] * c[2][1]) - c[0][1] * (c[1][0] * c[2][2] - c[1][2] * c[2][0]) + c[0][2] * (c[1][0] * c[2][1] - c[1][1] * c[2][0])) / det;
                }
                return x;
            };
            const V adobe = solve(toned), scene = solve(p);
            const V game = dng_shown(shown_by, { std::max(scene[0], 0.0) * headroom, std::max(scene[1], 0.0) * headroom, std::max(scene[2], 0.0) * headroom });
            for (int k = 0; k < 3; k++)
            {
                const double encode_a = std::pow(std::clamp(adobe[k], 0.0, 1.0), 1 / 2.2), encode_g = std::pow(game[k], 1 / 2.2);
                worst = std::max(worst, std::fabs(encode_a - encode_g) * 255);
            }
        }
        const char *names[] = { "Standard", "AgX", "AgX Punchy" };
        const std::string said = std::string(names[int(shown_by)]) + " at a headroom of " + std::to_string(int(headroom)) + ": the look table's nodes show in Adobe's processing as the look does, within 1.5 of 255 ("
            + std::to_string(worst) + ")";
        check(said.c_str(), worst < 1.5);
        }
    }
    {
        const float dark[] = { 0.0f, 0.0f, 0.0f };
        check("a black image gets a headroom of 1", float_at(parse(encode_dng({ dark, 1, 1 })), 50940, 2 * 128 + 1) == float(game_tone(0.25)));
    }
    {
        TonemapSettings ours;
        ours.bloom_strength = 0.5f;
        ours.exposure_ev = -2;
        const DngGrade game = dng_grade(ours, false), drawn = dng_grade(ours, true);
        check("the DNG takes the tone map's bloom strength and exposure while our tonemap pass draws, and 1 and 1 while the game's does",
            game.bloom_strength == 1 && game.exposure_scale == 1 && drawn.bloom_strength == 0.5f && drawn.exposure_scale == 0.25f);
        check("and the auto exposure's metered stops only while our tonemap pass meters", !drawn.auto_exposure);
        ours.auto_exposure = 0.6f;
        check("which the game's tone map never does", dng_grade(ours, true).auto_exposure && !dng_grade(ours, false).auto_exposure);
    }
    {
        DngJob job;
        check("id 0 is never accepted, since the status's 0 means none", !dng_develop(job, 0, 10) && job.state == DngState::none);
        const bool first = dng_develop(job, 7, 10);
        check("a DNG develops from the present it was asked at, and a second waits for it", first && job.id == 7 && job.state == DngState::developing
            && job.since == 10 && !dng_develop(job, 8, 11) && job.id == 7);
        check("nothing is written before it is ready", !dng_write(job, 7) && job.state == DngState::developing);
        check("an image read back for another id changes nothing", !dng_developed(job, 6, DngFailure::none, 12) && job.state == DngState::developing);
        const bool held = dng_developed(job, 7, DngFailure::none, 13);
        check("its own image makes it ready from that present, to be held", held && job.state == DngState::ready && job.since == 13);
        check("a write for another id is refused, and its own goes to the worker once", !dng_write(job, 8) && dng_write(job, 7)
            && job.state == DngState::writing && !dng_write(job, 7));
        check("no new DNG starts while one is written", !dng_develop(job, 8, 14) && job.id == 7);
        dng_written(job, 8, false);
        dng_written(job, 7, true);
        check("the worker's result for its id ends it written", job.state == DngState::written && job.failure == DngFailure::none);
        dng_develop(job, 8, 20);
        dng_developed(job, 8, DngFailure::none, 21);
        dng_write(job, 8);
        dng_written(job, 8, false);
        check("a file that could not be written fails it", job.state == DngState::failed && job.failure == DngFailure::write);

        DngJob late;
        dng_develop(late, 3, 100);
        check("a DNG may develop for 300 presents", !dng_expire(late, 400) && late.state == DngState::developing);
        check("and fails with no tone map draw after that", dng_expire(late, 401) && late.state == DngState::failed
            && late.failure == DngFailure::no_tonemap && !dng_expire(late, 5000));
        dng_develop(late, 4, 500);
        check("a failed read back fails it, with no image to hold", !dng_developed(late, 4, DngFailure::readback, 502) && late.state == DngState::failed
            && late.failure == DngFailure::readback);
        dng_develop(late, 5, 600);
        dng_developed(late, 5, DngFailure::none, 601);
        check("a ready image is held for 1800 presents and then dropped", !dng_expire(late, 2401) && dng_expire(late, 2402)
            && late.state == DngState::failed && late.failure == DngFailure::dropped && !dng_write(late, 5));
        dng_develop(late, 6, 3000);
        dng_developed(late, 6, DngFailure::none, 3001);
        check("a new DNG may start while one is ready, which drops it", dng_develop(late, 9, 3002) && late.id == 9 && late.state == DngState::developing
            && !dng_write(late, 6));
    }
    if (argc > 1)
    {
        // A 320x200 ramp, red across, green down and blue on the diagonal, up to 2, for macOS's raw decoder.
        const uint32_t width = 320, height = 200;
        std::vector<float> rgb(size_t(width) * height * 3);
        for (uint32_t y = 0; y < height; y++)
            for (uint32_t x = 0; x < width; x++)
            {
                float *p = &rgb[(size_t(y) * width + x) * 3];
                p[0] = 2.0f * x / width;
                p[1] = 2.0f * y / height;
                p[2] = (p[0] + p[1]) * 0.5f;
            }
        check("the 320x200 ramp is written", write_dng(std::string(argv[1]) + "/ramp.dng", { rgb.data(), width, height }));
    }
    std::printf("%s: %d failed\n", __FILE__, failures);
    return failures == 0 ? 0 : 1;
}
