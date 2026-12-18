#pragma once

#include <string>
#include <vector>

// Reader for Pitstop64 "kart pack" files (*.karts).
//
// A .karts file is a ZIP whose entries are one XML document per kart, written by Pitstop64's
// KartInfo.GetAsXML(formatForExternalSave: true). That export path deliberately rewrites every ROM
// offset (FileOffset / TextureOffset / PaletteOffset) to -1 "for Chomp Shop use or distribution", and
// because those offsets are -1 the pixel data is embedded inline instead of pointing back into a ROM.
// A pack is therefore self-contained and position independent, which is what makes it a usable source
// for building a SpaghettiKart mod archive.
namespace KartPack {

struct ImageInfo {
    std::string name;
    std::string format;   // Pitstop MK64Image Format attribute (CI4 / CI8 / RGBA16 ...)
    int width = 0;
    int height = 0;
    int pixelSize = 0;
    bool tkmkCompressed = false; // carries a TKMK00 block rather than a raw/palette image
    bool hasEmbeddedData = false;
};

struct KartInfo {
    std::string name;
    std::string originalKart;
    std::vector<ImageInfo> images;
    std::vector<std::string> animations; // "<name> (<type>) x<frames>"
    int portraitCount = 0;
    bool hasNamePlate = false;
};

struct Pack {
    std::string path;
    std::vector<KartInfo> karts;
    std::vector<std::string> problems; // entries that could not be understood, with a reason
};

// Opens the .karts zip and inventories it. Returns false (with `error` set) only when the file cannot
// be opened or holds no readable kart XML at all; per-entry trouble is reported in Pack::problems so a
// partially understood pack still tells you what it contains.
bool Inspect(const std::string& path, Pack& out, std::string& error);

// Human-readable inventory, the text shown in the dialog and written to the report file.
std::string Describe(const Pack& pack);

} // namespace KartPack
