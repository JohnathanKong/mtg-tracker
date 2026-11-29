// Shared, allocation-free parser for the on-wire MTG1 artwork header.
// Kept independent of ESP-IDF so it can be checked by a native host test.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace mtg_protocol {

constexpr std::size_t kArtworkBytes = 360u * 360u * 2u;
constexpr std::size_t kIconBytes = 24u * 24u * 4u;
constexpr std::size_t kMaxTextBytes = 128;
constexpr std::size_t kMaxLibraryBytes = 65536;

// Same CRC-32/ISO-HDLC for deck filenames, save keys and streamed bytes.
inline uint32_t updateCrc(uint32_t crc,const uint8_t *data,std::size_t size) {
    for(std::size_t i=0;i<size;++i) {
        crc^=data[i];
        for(int bit=0;bit<8;++bit)
            crc=(crc>>1)^((crc&1u)?0xEDB88320u:0u);
    }
    return crc;
}
inline uint32_t crc32(const uint8_t *data,std::size_t size) {
    return updateCrc(0xFFFFFFFFu,data,size)^0xFFFFFFFFu;
}
inline uint32_t textCrc(const char *text) {
    return crc32(reinterpret_cast<const uint8_t *>(text),std::strlen(text));
}

enum class ArtworkHeaderResult { Ok, Invalid, WrongSize };

struct ArtworkHeader {
    char id[9] = {};
    std::size_t bytes = 0;
    std::uint32_t crc = 0;
};

inline int hexDigit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

inline bool readHex8(const char *&cursor, std::uint32_t &value) {
    std::uint32_t parsed = 0;
    for (int i = 0; i < 8; ++i) {
        if (*cursor == '\0') return false;
        const int digit = hexDigit(*cursor++);
        if (digit < 0) return false;
        parsed = (parsed << 4) | std::uint32_t(digit);
    }
    value = parsed;
    return true;
}

// Header: MTG1 ART <8-hex deck ID> <decimal byte size> <8-hex CRC32>
// Consume every byte, with no sscanf scanset or platform-specific conversions.
inline ArtworkHeaderResult parseImageHeader(const char *command, ArtworkHeader &out,
                                            bool icon) {
    const char *prefix=icon?"MTG1 ICON ":"MTG1 ART ";
    const std::size_t prefixLength=std::strlen(prefix);
    if (!command || std::strncmp(command,prefix,prefixLength) != 0)
        return ArtworkHeaderResult::Invalid;

    const char *cursor = command + prefixLength;
    std::uint32_t id = 0;
    if (!readHex8(cursor, id) || *cursor++ != ' ')
        return ArtworkHeaderResult::Invalid;

    const char *sizeStart = cursor;
    std::size_t bytes = 0;
    while (*cursor >= '0' && *cursor <= '9') {
        const unsigned digit = unsigned(*cursor++ - '0');
        if (bytes > (std::numeric_limits<std::size_t>::max() - digit) / 10)
            return ArtworkHeaderResult::Invalid;
        bytes = bytes * 10 + digit;
    }
    if (cursor == sizeStart || *cursor++ != ' ')
        return ArtworkHeaderResult::Invalid;

    std::uint32_t crc = 0;
    if (!readHex8(cursor, crc) || *cursor != '\0')
        return ArtworkHeaderResult::Invalid;

    std::snprintf(out.id, sizeof(out.id), "%08lX", static_cast<unsigned long>(id));
    out.bytes = bytes;
    out.crc = crc;
    if(icon && (id==0 || id!=crc)) return ArtworkHeaderResult::Invalid;
    return bytes == (icon?kIconBytes:kArtworkBytes) ? ArtworkHeaderResult::Ok
                                  : ArtworkHeaderResult::WrongSize;
}
inline ArtworkHeaderResult parseArtworkHeader(const char *command,ArtworkHeader &out) {
    return parseImageHeader(command,out,false);
}
inline ArtworkHeaderResult parseIconHeader(const char *command,ArtworkHeader &out) {
    return parseImageHeader(command,out,true);
}
// CHECK uses the identical strict header validation as the upload.
inline ArtworkHeaderResult parseCheckHeader(const char *command,ArtworkHeader &out,bool &icon) {
    if(!command || std::strncmp(command,"MTG1 CHECK ",11)!=0)
        return ArtworkHeaderResult::Invalid;
    const char *body=command+11;
    icon=std::strncmp(body,"ICON ",5)==0;
    if(!icon && std::strncmp(body,"ART ",4)!=0) return ArtworkHeaderResult::Invalid;
    char header[96];
    const int length=std::snprintf(header,sizeof(header),"MTG1 %s",body);
    if(length<0 || length>=int(sizeof(header))) return ArtworkHeaderResult::Invalid;
    return parseImageHeader(header,out,icon);
}
// Verify the bytes on storage, not a desktop-side cache or a remembered CRC.
// Bounded read buffer; rejects missing, truncated, oversized or corrupt data.
inline bool fileMatches(std::FILE *file,std::size_t expected,uint32_t crc) {
    if(!file) return false;
    if(std::fseek(file,0,SEEK_END)!=0 || std::ftell(file)!=static_cast<long>(expected) ||
       std::fseek(file,0,SEEK_SET)!=0) return false;
    uint8_t buffer[1024];
    std::size_t remaining=expected;
    uint32_t running=0xFFFFFFFFu;
    while(remaining) {
        const std::size_t want=remaining<sizeof(buffer)?remaining:sizeof(buffer);
        if(std::fread(buffer,1,want,file)!=want) return false;
        running=updateCrc(running,buffer,want);
        remaining-=want;
    }
    return std::fgetc(file)==EOF && !std::ferror(file) && (running^0xFFFFFFFFu)==crc;
}
// A nonzero eight-digit uppercase CRC identifies the exact RGBA contents.
inline uint32_t iconReference(const char *s) {
    if(!s) return 0;
    const char *cursor=s;
    uint32_t value=0;
    if(!readHex8(cursor,value) || *cursor!='\0') return 0;
    for(const char *p=s;*p;++p)
        if(*p>='a' && *p<='f') return 0;
    return value;
}
inline void iconPath(char (&path)[40],uint32_t ref) {
    std::snprintf(path,sizeof(path),"/mtg/i%08lX.rgba",static_cast<unsigned long>(ref));
}

} // namespace mtg_protocol
