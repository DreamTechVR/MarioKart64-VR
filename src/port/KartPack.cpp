#include "KartPack.h"

#include <algorithm>
#include <cstring>
#include <sstream>

#include <zip.h>

#include "spdlog/spdlog.h"

// Deliberately NOT using an XML library here. The only consumer is this inventory pass, the documents are
// flat attribute-only XML, and a tolerant scanner keeps the pack reader from failing outright on a schema
// detail Pitstop writes that we have not seen yet - it just reports what it did recognise.
namespace {

// Case-insensitive search so a renamed/recased attribute still matches.
size_t FindNoCase(const std::string& hay, const std::string& needle, size_t from = 0) {
    if (needle.empty() || hay.size() < needle.size()) {
        return std::string::npos;
    }
    auto it = std::search(hay.begin() + static_cast<long>(std::min(from, hay.size())), hay.end(), needle.begin(),
                          needle.end(),
                          [](char a, char b) { return std::tolower((unsigned char) a) == std::tolower((unsigned char) b); });
    return it == hay.end() ? std::string::npos : static_cast<size_t>(it - hay.begin());
}

// Value of name="..." starting the search at `from`, or "" when absent.
std::string Attr(const std::string& xml, const std::string& name, size_t from = 0) {
    const std::string key = name + "=\"";
    size_t at = FindNoCase(xml, key, from);
    if (at == std::string::npos) {
        return "";
    }
    at += key.size();
    size_t end = xml.find('"', at);
    return end == std::string::npos ? "" : xml.substr(at, end - at);
}

int AttrInt(const std::string& xml, const std::string& name, size_t from = 0, int fallback = 0) {
    const std::string v = Attr(xml, name, from);
    if (v.empty()) {
        return fallback;
    }
    try {
        return std::stoi(v);
    } catch (...) {
        return fallback;
    }
}

size_t CountTag(const std::string& xml, const std::string& tag) {
    size_t n = 0;
    const std::string open = "<" + tag;
    for (size_t at = FindNoCase(xml, open); at != std::string::npos; at = FindNoCase(xml, open, at + 1)) {
        // Guard against <Palettes> counting as <Palette>: the next char must end the tag name.
        const char next = at + open.size() < xml.size() ? xml[at + open.size()] : '>';
        if (next == '>' || next == ' ' || next == '/' || next == '\t' || next == '\r' || next == '\n') {
            n++;
        }
    }
    return n;
}

void ParseKartXml(const std::string& xml, const std::string& entryName, KartPack::Pack& pack) {
    KartPack::KartInfo kart;
    kart.name = Attr(xml, "Name");
    if (kart.name.empty()) {
        kart.name = entryName;
    }
    kart.originalKart = Attr(xml, "Original");

    // One ImageInfo per <MK64Image> element.
    const std::string openImg = "<MK64Image";
    for (size_t at = FindNoCase(xml, openImg); at != std::string::npos; at = FindNoCase(xml, openImg, at + 1)) {
        size_t end = xml.find('>', at);
        if (end == std::string::npos) {
            break;
        }
        // Attributes live in the opening tag; embedded pixel data is a child element, so look for the
        // element's extent to decide whether data travelled with it.
        const std::string tag = xml.substr(at, end - at);
        size_t extentEnd = xml.find("</MK64Image", end);
        const std::string body = extentEnd == std::string::npos ? std::string() : xml.substr(end, extentEnd - end);

        KartPack::ImageInfo img;
        img.name = Attr(tag, "ImageName");
        img.format = Attr(tag, "Format");
        img.width = AttrInt(tag, "Width");
        img.height = AttrInt(tag, "Height");
        img.pixelSize = AttrInt(tag, "PixelSize");
        img.tkmkCompressed = FindNoCase(body, "TKMK") != std::string::npos;
        img.hasEmbeddedData = !body.empty() && FindNoCase(body, "<") != std::string::npos;
        kart.images.push_back(img);
    }

    // Animation series: name + type + frame count.
    const std::string openAnim = "<Animation";
    for (size_t at = FindNoCase(xml, openAnim); at != std::string::npos; at = FindNoCase(xml, openAnim, at + 1)) {
        const char next = at + openAnim.size() < xml.size() ? xml[at + openAnim.size()] : '>';
        if (next != '>' && next != ' ') { // skip the <Animations> wrapper
            continue;
        }
        size_t end = xml.find('>', at);
        size_t extentEnd = FindNoCase(xml, "</Animation>", at);
        if (end == std::string::npos || extentEnd == std::string::npos) {
            continue;
        }
        const std::string tag = xml.substr(at, end - at);
        const std::string body = xml.substr(end, extentEnd - end);
        std::ostringstream line;
        line << Attr(tag, "Name") << " (" << Attr(tag, "AnimationType") << ") x" << CountTag(body, "Image");
        kart.animations.push_back(line.str());
    }

    size_t portraitsAt = FindNoCase(xml, "<Portraits");
    if (portraitsAt != std::string::npos) {
        size_t portraitsEnd = FindNoCase(xml, "</Portraits>", portraitsAt);
        if (portraitsEnd != std::string::npos) {
            kart.portraitCount = static_cast<int>(
                CountTag(xml.substr(portraitsAt, portraitsEnd - portraitsAt), "MK64Image"));
        }
    }
    kart.hasNamePlate = FindNoCase(xml, "<NamePlate") != std::string::npos;

    if (kart.images.empty() && kart.animations.empty()) {
        pack.problems.push_back(entryName + ": no <MK64Image> or <Animation> elements - not a kart document?");
        return;
    }
    pack.karts.push_back(std::move(kart));
}

} // namespace

namespace KartPack {

bool Inspect(const std::string& path, Pack& out, std::string& error) {
    out = Pack{};
    out.path = path;

    int zipError = 0;
    zip_t* archive = zip_open(path.c_str(), ZIP_RDONLY, &zipError);
    if (archive == nullptr) {
        zip_error_t ze;
        zip_error_init_with_code(&ze, zipError);
        error = std::string("Could not open as a zip archive: ") + zip_error_strerror(&ze);
        zip_error_fini(&ze);
        return false;
    }

    const zip_int64_t entries = zip_get_num_entries(archive, 0);
    for (zip_int64_t i = 0; i < entries; i++) {
        const char* name = zip_get_name(archive, i, 0);
        if (name == nullptr) {
            continue;
        }
        const std::string entryName = name;
        if (!entryName.empty() && entryName.back() == '/') {
            continue; // directory entry
        }

        zip_stat_t st;
        if (zip_stat_index(archive, i, 0, &st) != 0 || (st.valid & ZIP_STAT_SIZE) == 0) {
            out.problems.push_back(entryName + ": could not stat entry");
            continue;
        }
        // Kart XML is small; refuse anything implausible rather than allocating it.
        if (st.size > 64u * 1024u * 1024u) {
            out.problems.push_back(entryName + ": entry too large to be kart XML, skipped");
            continue;
        }

        zip_file_t* f = zip_fopen_index(archive, i, 0);
        if (f == nullptr) {
            out.problems.push_back(entryName + ": could not open entry");
            continue;
        }
        std::string xml(static_cast<size_t>(st.size), '\0');
        const zip_int64_t got = zip_fread(f, xml.data(), st.size);
        zip_fclose(f);
        if (got < 0 || static_cast<zip_uint64_t>(got) != st.size) {
            out.problems.push_back(entryName + ": short read");
            continue;
        }

        ParseKartXml(xml, entryName, out);
    }
    zip_close(archive);

    if (out.karts.empty()) {
        error = out.problems.empty() ? "No kart documents found inside the pack."
                                     : "No kart documents could be read. First problem: " + out.problems.front();
        return false;
    }
    return true;
}

std::string Describe(const Pack& pack) {
    std::ostringstream o;
    o << "Pitstop kart pack: " << pack.path << "\n";
    o << pack.karts.size() << " kart(s)\n";
    for (const KartInfo& k : pack.karts) {
        size_t tkmk = 0, embedded = 0;
        for (const ImageInfo& img : k.images) {
            tkmk += img.tkmkCompressed ? 1 : 0;
            embedded += img.hasEmbeddedData ? 1 : 0;
        }
        o << "\n  " << k.name;
        if (!k.originalKart.empty()) {
            o << "  (based on " << k.originalKart << ")";
        }
        o << "\n    images     : " << k.images.size() << "  (" << embedded << " with embedded data, " << tkmk
          << " TKMK00)\n";
        o << "    portraits  : " << k.portraitCount << "\n";
        o << "    nameplate  : " << (k.hasNamePlate ? "yes" : "no") << "\n";
        o << "    animations : " << k.animations.size() << "\n";
        for (const std::string& a : k.animations) {
            o << "        " << a << "\n";
        }
        // A couple of representative images is enough to confirm the formats we would have to decode.
        size_t shown = 0;
        for (const ImageInfo& img : k.images) {
            if (shown++ >= 6) {
                o << "        ...\n";
                break;
            }
            o << "        " << (img.name.empty() ? "(unnamed)" : img.name) << "  " << img.width << "x" << img.height
              << "  " << (img.format.empty() ? "?" : img.format) << (img.tkmkCompressed ? "  [TKMK00]" : "") << "\n";
        }
    }
    if (!pack.problems.empty()) {
        o << "\n" << pack.problems.size() << " problem(s):\n";
        for (const std::string& p : pack.problems) {
            o << "    " << p << "\n";
        }
    }
    return o.str();
}

} // namespace KartPack
