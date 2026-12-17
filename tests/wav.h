// SPDX-License-Identifier: MIT
// Minimal 16-bit PCM WAV writer for the demo renders.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace wav
{
inline void put16(std::vector<uint8_t>& b, uint16_t v)
{
    b.push_back(static_cast<uint8_t>(v & 0xff));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
}
inline void put32(std::vector<uint8_t>& b, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
}

// Writes stereo 16-bit PCM. `l` and `r` must have the same length.
inline bool write(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, uint32_t rate = 44100)
{
    if (l.size() != r.size())
        return false;
    const uint32_t dataBytes = static_cast<uint32_t>(l.size() * 4);
    std::vector<uint8_t> head;
    head.insert(head.end(), {'R', 'I', 'F', 'F'});
    put32(head, 36 + dataBytes);
    head.insert(head.end(), {'W', 'A', 'V', 'E'});
    head.insert(head.end(), {'f', 'm', 't', ' '});
    put32(head, 16);
    put16(head, 1); // PCM
    put16(head, 2); // stereo
    put32(head, rate);
    put32(head, rate * 4); // byte rate
    put16(head, 4);        // block align
    put16(head, 16);       // bits
    head.insert(head.end(), {'d', 'a', 't', 'a'});
    put32(head, dataBytes);
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (! f)
        return false;
    std::fwrite(head.data(), 1, head.size(), f);
    for (size_t i = 0; i < l.size(); ++i)
    {
        const float lv = l[i] < -1.0f ? -1.0f : l[i] > 1.0f ? 1.0f : l[i];
        const float rv = r[i] < -1.0f ? -1.0f : r[i] > 1.0f ? 1.0f : r[i];
        std::vector<uint8_t> s;
        put16(s, static_cast<uint16_t>(static_cast<int16_t>(lv * 32767.0f)));
        put16(s, static_cast<uint16_t>(static_cast<int16_t>(rv * 32767.0f)));
        std::fwrite(s.data(), 1, 4, f);
    }
    std::fclose(f);
    return true;
}
} // namespace wav
