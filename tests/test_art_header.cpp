#include "mtg_protocol.h"

#include <cassert>
#include <cstring>
#include <iostream>

using mtg_protocol::ArtworkHeader;
using mtg_protocol::ArtworkHeaderResult;

int main() {
    ArtworkHeader header;
    const char *check="123456789";
    assert(mtg_protocol::textCrc(check)==0xCBF43926u);
    const auto *data=reinterpret_cast<const uint8_t *>(check);
    const auto first=mtg_protocol::updateCrc(0xFFFFFFFFu,data,4);
    assert((mtg_protocol::updateCrc(first,data+4,5)^0xFFFFFFFFu)==0xCBF43926u);
    assert(mtg_protocol::parseArtworkHeader(
        "MTG1 ART A1B2C3D4 259200 0123ABCD", header) == ArtworkHeaderResult::Ok);
    assert(std::strcmp(header.id, "A1B2C3D4") == 0);
    assert(header.bytes == 259200);
    assert(header.crc == 0x0123ABCDu);

    assert(mtg_protocol::parseArtworkHeader(
        "MTG1 ART a1b2c3d4 259200 89abcdef", header) == ArtworkHeaderResult::Ok);
    assert(std::strcmp(header.id, "A1B2C3D4") == 0);
    assert(header.crc == 0x89ABCDEFu);

    assert(mtg_protocol::parseArtworkHeader(
        "MTG1 ART A1B2C3D4 64800 0123ABCD", header) == ArtworkHeaderResult::WrongSize);
    assert(header.bytes == 64800);

    const char *bad[] = {
        "MTG1 ART A1B2C3D4 259200 0123ABCG",
        "MTG1 ART A1B2C3D 259200 0123ABCD",
        "MTG1 ART A1B2C3D4 -1 0123ABCD",
        "MTG1 ART A1B2C3D4 259200 0123ABCD trailing",
        "MTG1 ART A1B2C3D4 259200",
        "MTG1 ART A1B2C3D4 99999999999999999999999999 0123ABCD",
        "MTG1 ART A1B2C3D4 259200 0123ABCD ",
        "MTG1 BEGIN 259200 0123ABCD"
    };
    for (const char *line : bad)
        assert(mtg_protocol::parseArtworkHeader(line, header) == ArtworkHeaderResult::Invalid);

    assert(mtg_protocol::parseIconHeader("MTG1 ICON A1B2C3D4 2304 A1B2C3D4",header)==ArtworkHeaderResult::Ok);
    assert(header.bytes==2304 && header.crc==0xA1B2C3D4u);
    assert(mtg_protocol::parseIconHeader("MTG1 ICON A1B2C3D4 2303 A1B2C3D4",header)==ArtworkHeaderResult::WrongSize);
    assert(mtg_protocol::parseIconHeader("MTG1 ICON A1B2C3D4 2304 00000001",header)==ArtworkHeaderResult::Invalid);
    assert(mtg_protocol::parseIconHeader("MTG1 ICON 00000000 2304 00000000",header)==ArtworkHeaderResult::Invalid);
    assert(mtg_protocol::iconReference("A1B2C3D4")==0xA1B2C3D4u);
    assert(mtg_protocol::iconReference("A1B2C3D4X")==0);
    assert(mtg_protocol::iconReference("a1b2c3d4")==0);
    assert(mtg_protocol::iconReference("A1")==0);
    char path[40];mtg_protocol::iconPath(path,0xA1B2C3D4u);
    assert(std::strcmp(path,"/mtg/iA1B2C3D4.rgba")==0);
    bool icon=false;
    assert(mtg_protocol::parseCheckHeader("MTG1 CHECK ART 00000000 259200 00000000",header,icon)==ArtworkHeaderResult::Ok && !icon);
    assert(mtg_protocol::parseCheckHeader("MTG1 CHECK ICON A1B2C3D4 2304 A1B2C3D4",header,icon)==ArtworkHeaderResult::Ok && icon);
    assert(mtg_protocol::parseCheckHeader("MTG1 CHECK ICON A1B2C3D4 2304 00000001",header,icon)==ArtworkHeaderResult::Invalid);
    assert(mtg_protocol::parseCheckHeader("MTG1 CHECK FILE 00000000 259200 00000000",header,icon)==ArtworkHeaderResult::Invalid);
    assert(mtg_protocol::parseCheckHeader("MTG1 CHECK ART 00000000 1 00000000",header,icon)==ArtworkHeaderResult::WrongSize);
    std::FILE *file=std::tmpfile();
    assert(file);
    assert(std::fwrite(data,1,9,file)==9 && std::fflush(file)==0);
    assert(mtg_protocol::fileMatches(file,9,0xCBF43926u));
    assert(!mtg_protocol::fileMatches(file,8,0xCBF43926u));
    assert(!mtg_protocol::fileMatches(file,10,0xCBF43926u));
    assert(!mtg_protocol::fileMatches(file,9,0));
    assert(std::fseek(file,0,SEEK_SET)==0 && std::fputc('X',file)!=EOF && std::fflush(file)==0);
    assert(!mtg_protocol::fileMatches(file,9,0xCBF43926u));
    std::fclose(file);
    assert(!mtg_protocol::fileMatches(nullptr,9,0xCBF43926u));
    std::cout << "Artwork, icon and incremental sync tests passed\n";
}
