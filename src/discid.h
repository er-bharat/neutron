#pragma once
// Tells PS1, PS2 and PSP discs apart by reading their ISO9660 file system.
// Plain C++, so it can be tested without Qt.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <string>

namespace discid {

// Reads the 2048 data bytes of one sector.
inline bool readSector(std::ifstream &f, uint64_t lba, int stride, int skip, std::string &out)
{
    out.assign(2048, '\0');
    f.clear();
    f.seekg(static_cast<std::streamoff>(lba * stride + skip));
    f.read(&out[0], 2048);
    return f.gcount() == 2048;
}

inline uint32_t le32(const std::string &s, size_t at)
{
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i)
        v = (v << 8) | static_cast<unsigned char>(s[at + i]);
    return v;
}

// "ps1", "ps2", "psp", or empty if this is none of them.
inline std::string playstation(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return {};

    // .iso, then raw .bin (mode 1 and mode 2), then 2336-byte images.
    const int layouts[][2] = {{2048, 0}, {2352, 16}, {2352, 24}, {2336, 8}};
    for (const auto &layout : layouts) {
        const int stride = layout[0], skip = layout[1];
        std::string pvd;
        if (!readSector(f, 16, stride, skip, pvd) || pvd.compare(1, 5, "CD001") != 0)
            continue;

        // The root directory record sits at byte 156 of the volume descriptor.
        const uint32_t root = le32(pvd, 158);
        const uint32_t sectors = std::min<uint32_t>((le32(pvd, 166) + 2047) / 2048, 64);
        uint32_t cnfLba = 0, cnfSize = 0;
        bool psxExe = false;

        for (uint32_t s = 0; s < sectors; ++s) {
            std::string dir;
            if (!readSector(f, uint64_t(root) + s, stride, skip, dir))
                break;
            size_t at = 0;
            while (at + 34 <= dir.size()) {
                const size_t len = static_cast<unsigned char>(dir[at]);
                if (len < 34 || at + len > dir.size())
                    break; // records never cross a sector
                const size_t nameLen = static_cast<unsigned char>(dir[at + 32]);
                std::string name = dir.substr(at + 33, std::min(nameLen, len - 33));
                name = name.substr(0, name.find(';')); // drop the ";1" version
                for (char &c : name)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (name == "PSP_GAME")
                    return "psp";
                if (name == "SYSTEM.CNF") {
                    cnfLba = le32(dir, at + 2);
                    cnfSize = le32(dir, at + 10);
                }
                psxExe = psxExe || name == "PSX.EXE";
                at += len;
            }
        }

        // PS2 discs name their program with BOOT2, PS1 discs with BOOT.
        std::string cnf;
        if (cnfLba && readSector(f, cnfLba, stride, skip, cnf)) {
            cnf.resize(std::min<size_t>(cnfSize, cnf.size()));
            for (char &c : cnf)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (cnf.find("BOOT2") != std::string::npos)
                return "ps2";
            if (cnf.find("BOOT") != std::string::npos)
                return "ps1";
        }
        return psxExe ? "ps1" : ""; // some early PS1 discs have no SYSTEM.CNF
    }
    return {};
}

} // namespace discid
