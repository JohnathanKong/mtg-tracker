#pragma once
// Independent native alpha font for the full-screen editor, in flash.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mtg_editor_font {
constexpr int kFaceCount=3,kGlyphCount=95;
struct Glyph {
    uint8_t width=0,height=0,advance=0;
    int8_t left=0,top=0;
    const uint8_t *alpha=nullptr;
};
struct Face {
    uint8_t size=0;
    Glyph glyphs[kGlyphCount]{};
};
struct Font {
    Face faces[kFaceCount]{};
    bool load(const uint8_t *data,std::size_t len) {
        if(!data||len<5||std::memcmp(data,"ELF1",4)!=0||data[4]!=kFaceCount)
            return false;
        const uint8_t *p=data+5,*end=data+len;
        for(auto &face:faces) {
            if(end-p<2) return false;
            face.size=*p++;
            if(face.size<8||face.size>24||*p++!=kGlyphCount) return false;
            for(auto &g:face.glyphs) {
                if(end-p<5) return false;
                g.width=*p++;g.height=*p++;
                g.left=static_cast<int8_t>(*p++);g.top=static_cast<int8_t>(*p++);
                g.advance=*p++;
                if(g.width>24||g.height>24||g.advance==0||g.advance>24 ||
                   ((g.width==0)!=(g.height==0))) return false;
                const std::size_t bytes=std::size_t(g.width)*g.height;
                if(std::size_t(end-p)<bytes) return false;
                g.alpha=p;p+=bytes;
            }
        }
        return p==end;
    }
};
// Preserve ordinary title-case letters. Replace a non-ASCII UTF-8 codepoint
// once rather than drawing its individual continuation bytes.
inline void asciiLabel(const char *src,char *out,std::size_t cap) {
    if(!cap) return;
    std::size_t n=0;
    for(const unsigned char *p=reinterpret_cast<const unsigned char *>(src);*p && n+1<cap;++p) {
        if(*p>=32 && *p<=126) out[n++]=char(*p);
        else {
            out[n++]='?';
            if(*p>=192) while((p[1]&0xc0u)==0x80u) ++p;
        }
    }
    out[n]=0;
}
inline int width(const Face &face,const char *text,int &left) {
    bool visible=false;int pen=0,right=0;left=0;
    for(const unsigned char *p=reinterpret_cast<const unsigned char *>(text);*p;++p) {
        const auto &g=face.glyphs[*p-32];
        if(g.width&&g.height) {
            const int x=pen+g.left,r=x+g.width;
            if(!visible){left=x;right=r;visible=true;}
            else {if(x<left)left=x;if(r>right)right=r;}
        }
        pen+=g.advance;
    }
    return visible?right-left:0;
}
}
