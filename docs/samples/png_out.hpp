#ifndef GFX3_DOC_PNG_OUT_HPP
#define GFX3_DOC_PNG_OUT_HPP
// Writes a 24-bit PNG, for the documentation's pictures only: gfx reads PNGs and doesn't
// write them. DEFLATE's fixed codes with a one entry match table: small code, fair files.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <vector>

namespace docs {
class png_writer final {
    std::vector<uint8_t> m_out;
    uint32_t m_bits = 0;
    int m_count = 0;

    static uint32_t crc(const uint8_t* p, size_t n) {
        uint32_t c = 0xFFFFFFFFu;
        while (n--) {
            c ^= *p++;
            for (int i = 0; i < 8; ++i) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
        return ~c;
    }
    static void put32(std::vector<uint8_t>& to, uint32_t v) {
        for (int s = 24; s >= 0; s -= 8) to.push_back(uint8_t(v >> s));
    }
    void bits(uint32_t v, int n) {
        m_bits |= v << m_count;
        for (m_count += n; m_count >= 8; m_count -= 8, m_bits >>= 8) m_out.push_back(uint8_t(m_bits));
    }
    // Huffman codes go in most significant bit first
    void code(uint32_t v, int n) {
        uint32_t r = 0;
        for (int i = 0; i < n; ++i) r |= ((v >> i) & 1) << (n - 1 - i);
        bits(r, n);
    }
    void symbol(int s) {
        if (s < 144) code(uint32_t(0x30 + s), 8);
        else if (s < 256) code(uint32_t(0x190 + s - 144), 9);
        else if (s < 280) code(uint32_t(s - 256), 7);
        else code(uint32_t(0xC0 + s - 280), 8);
    }
    // a length or a distance: the code whose range holds it, then its extra bits
    static int range(int value, const int* base, int count) {
        int i = count - 1;
        while (base[i] > value) --i;
        return i;
    }
    void deflate(const std::vector<uint8_t>& in) {
        static const int len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const int len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const int dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        std::vector<int> last(1 << 15, -40000);
        bits(1, 1);  // the last block
        bits(1, 2);  // with the fixed codes
        const int n = int(in.size());
        for (int i = 0; i < n;) {
            int length = 0, distance = 0;
            if (i + 3 <= n) {
                const uint32_t h = ((in[size_t(i)] | (uint32_t(in[size_t(i) + 1]) << 8) | (uint32_t(in[size_t(i) + 2]) << 16)) * 2654435761u) >> 17;
                const int at = last[h];
                last[h] = i;
                if (i - at <= 32768 && at >= 0) {
                    while (length < 258 && i + length < n && in[size_t(at + length)] == in[size_t(i + length)]) ++length;
                    distance = i - at;
                }
            }
            if (length < 4) {
                symbol(in[size_t(i++)]);
                continue;
            }
            const int l = range(length, len_base, 29);
            symbol(257 + l);
            bits(uint32_t(length - len_base[l]), len_extra[l]);
            const int d = range(distance, dist_base, 30);
            code(uint32_t(d), 5);
            bits(uint32_t(distance - dist_base[d]), d < 2 ? 0 : d / 2 - 1);
            i += length;
        }
        symbol(256);
        if (m_count) bits(0, 8 - m_count);
    }
    static bool chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
        std::vector<uint8_t> all;
        put32(all, uint32_t(data.size()));
        for (int i = 0; i < 4; ++i) all.push_back(uint8_t(type[i]));
        all.insert(all.end(), data.begin(), data.end());
        put32(all, crc(all.data() + 4, all.size() - 4));
        return fwrite(all.data(), 1, all.size(), f) == all.size();
    }

   public:
    // get(x, y) gives 0x00RRGGBB
    template <typename Get>
    static bool write(const char* path, int width, int height, Get get) {
        std::vector<uint8_t> raw, above(size_t(width) * 3), row(size_t(width) * 3);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint32_t c = get(x, y);
                for (int i = 0; i < 3; ++i) row[size_t(x * 3 + i)] = uint8_t(c >> (16 - 8 * i));
            }
            // each row as whichever of no filter, sub and up is the smallest
            long best_sum = -1;
            std::vector<uint8_t> best;
            for (int filter = 0; filter < 3; ++filter) {
                std::vector<uint8_t> line(1, uint8_t(filter));
                long sum = 0;
                for (int i = 0; i < width * 3; ++i) {
                    const uint8_t from = filter == 0 ? uint8_t(0) : filter == 1 ? (i < 3 ? uint8_t(0) : row[size_t(i - 3)]) : above[size_t(i)];
                    line.push_back(uint8_t(row[size_t(i)] - from));
                    sum += abs(int(int8_t(line.back())));
                }
                if (best_sum < 0 || sum < best_sum) {
                    best_sum = sum;
                    best = line;
                }
            }
            raw.insert(raw.end(), best.begin(), best.end());
            above = row;
        }
        png_writer z;
        z.m_out = {0x78, 0x01};
        z.deflate(raw);
        uint32_t a = 1, b = 0;
        for (uint8_t v : raw) {
            a = (a + v) % 65521;
            b = (b + a) % 65521;
        }
        put32(z.m_out, (b << 16) | a);
        FILE* f = fopen(path, "wb");
        if (!f) return false;
        static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
        std::vector<uint8_t> head;
        put32(head, uint32_t(width));
        put32(head, uint32_t(height));
        for (uint8_t v : {8, 2, 0, 0, 0}) head.push_back(v);
        bool ok = fwrite(signature, 1, 8, f) == 8;
        ok = ok && chunk(f, "IHDR", head) && chunk(f, "IDAT", z.m_out) && chunk(f, "IEND", {});
        return fclose(f) == 0 && ok;
    }
};
}  // namespace docs
#endif
