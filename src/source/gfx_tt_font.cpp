#include <string.h>
#include <gfx_tt_font.hpp>
// compiles the one copy of stb_truetype that GFX uses (see gfx_stb_truetype.h)
#define GFX_STBTT_IMPLEMENTATION
#include "gfx_stb_truetype.h"

namespace gfx {
// what m_info points to: the font info, and the read cache it reads through.
// info must stay first: the rest of this file casts m_info to stbtt_fontinfo*.
struct tt_font_info {
    stbtt_fontinfo info;
    stbtt_stream_cache cache;
};

tt_font::tt_font(stream& stream, float size, font_size_units units, bool initialize) : m_info(nullptr), m_stream(&stream),m_size(size),m_units(units) {
    if(initialize) {
        this->initialize();
    }
}
tt_font::tt_font() : m_info(nullptr), m_stream(nullptr), m_line_height(0),m_scale(NAN),m_size(0),m_units(font_size_units::em) {
}

tt_font::~tt_font() {
    deinitialize();
}
tt_font::tt_font(tt_font&& rhs) : m_info(rhs.m_info),m_stream(rhs.m_stream), m_line_height(rhs.m_line_height),m_line_advance(rhs.m_line_advance),m_base_line(rhs.m_base_line),m_scale(rhs.m_scale),m_size(rhs.m_size),m_units(rhs.m_units) {
    rhs.m_info = nullptr;
}
tt_font& tt_font::operator=(tt_font&& rhs) {
    deinitialize();
    m_info=rhs.m_info;
    m_stream=rhs.m_stream;
    m_line_height=rhs.m_line_height;
    m_line_advance=rhs.m_line_advance;
    m_base_line=rhs.m_base_line;
    m_scale=rhs.m_scale;
    m_size=rhs.m_size;
    m_units=rhs.m_units;
    rhs.m_info = nullptr;
    return *this;
}
void tt_font::set_size() {
    switch(m_units) {
    case font_size_units::px:
        m_scale = stbtt_ScaleForPixelHeight((stbtt_fontinfo*) m_info,m_size);
        break;
    default: // pt
        m_scale = stbtt_ScaleForMappingEmToPixels((stbtt_fontinfo*) m_info,m_size);
        break;
    }
    int line_gap, ascent,descent; 
    stbtt_GetFontVMetrics((stbtt_fontinfo*) m_info, &ascent, &descent, &line_gap);
    m_line_height = (int)(m_scale * (ascent - descent));
    m_line_advance = (int)(m_scale * (ascent - descent + line_gap));
    m_base_line = (m_scale * (line_gap - descent));
}
gfx_result tt_font::initialize() {
    if(m_info!=nullptr) {
        return gfx_result::success;
    }
    if(m_size!=m_size || 0.0f>=m_size) {
        return gfx_result::invalid_argument;
    }
    if(m_stream==nullptr) {
        return gfx_result::invalid_argument;
    }
    tt_font_info* fi = (tt_font_info*)STBTT_malloc(sizeof(tt_font_info),NULL);
    if(fi==nullptr) {
        return gfx_result::out_of_memory;
    }
    fi->cache.init(m_stream);
    stbtt_fontinfo* info = &fi->info;
    const int offset = stbtt_GetFontOffsetForIndex(&fi->cache, 0);
    if(offset < 0 || !stbtt_InitFont(info,&fi->cache, offset)) {
        // don't leave a half-initialized font behind: initialized() would
        // report true and later calls would use it
        STBTT_free(fi,NULL);
        return gfx_result::invalid_format;
    }
    m_info = fi;
    // check if font  has kerning tables to use, else disable kerning automatically.
    if(stbtt_KernTableCheck(info) == 0) {
        m_kerning = false; // disable kerning if font has no tables. 
    } else {
        m_kerning = true;
    }

    set_size();
    return gfx_result::success;
}
void tt_font::size(float size, font_size_units units) {
    m_units = units;
    m_size = size;
    if(!this->initialized()) {
        return;    
    }
    set_size();
}
uint32_t tt_font::cache_stamp() const {
    // glyphs depend on the scale (size and units) and on which font data is
    // loaded; fold them into one value
    uint32_t bits;
    memcpy(&bits,&m_scale,sizeof(bits));
    const uintptr_t info = (uintptr_t)m_info;
    return (bits ^ (uint32_t)info ^ (uint32_t)(info >> 16) * 2654435761u) | 1u;
}
bool tt_font::initialized() const {
    return m_info!=nullptr;
}
void tt_font::deinitialize() {
    if(m_info!=nullptr) {
        STBTT_free(m_info,NULL);
        m_info = nullptr;
    }
}
gfx_result tt_font::on_measure(int32_t codepoint1,int32_t codepoint2, font_glyph_info* out_glyph_info) const {
    if(m_info==nullptr) {
        return gfx_result::invalid_state;
    }
    uint32_t g1 = stbtt_FindGlyphIndex((stbtt_fontinfo*)m_info,codepoint1);
    if(g1==0) {
        return gfx_result::not_supported;
    }
    out_glyph_info->glyph_index1 = g1;
    uint32_t g2 = 0;
    out_glyph_info->glyph_index2 = 0;
    if(codepoint2!=0) {
        g2 = stbtt_FindGlyphIndex((stbtt_fontinfo*)m_info,codepoint2);
        if(g2==0) {
            return gfx_result::not_supported;
        }
        out_glyph_info->glyph_index2 = g2;
    }
    int x1, y1, x2, y2;
    stbtt_GetGlyphBitmapBox((stbtt_fontinfo*)m_info, g1, m_scale, m_scale, &x1, &y1, &x2, &y2);
    //printf("(%d,%d)-(%d,%d) @ %d\n",x1,y1,x2,y2,(m_line_advance));
    out_glyph_info->dimensions.width = x2-x1+1;
    out_glyph_info->dimensions.height = y2-y1+1;
    out_glyph_info->offset.x = x1;
    out_glyph_info->offset.y = m_line_height+y1;
    //printf("offset (%d,%d)\n",(int)out_glyph_info->offset.x,(int)out_glyph_info->offset.y);
    int advw=0;
    int lsb=0;
    stbtt_GetGlyphHMetrics((stbtt_fontinfo*)m_info,g1,&advw,&lsb);
    if(!m_kerning) {
        out_glyph_info->advance_width = (uint16_t)floor(((float)advw * m_scale) +
                                         0.5f); /*Horizontal space required by the glyph in [px]*/;
    } else {
        int k = stbtt_GetGlyphKernAdvance((stbtt_fontinfo*)m_info, g1, g2);
        out_glyph_info->advance_width = (uint16_t)floor((((float)advw + (float)k) * m_scale) + 0.5f);
    }
    return gfx_result::success;
}
gfx_result tt_font::on_draw(gfx::bitmap<gfx::alpha_pixel<8>>& destination,int32_t codepoint, int32_t glyph_index) const {
    if(m_info==nullptr) {
        return gfx_result::invalid_state;
    }
    if(glyph_index==-1) {
        glyph_index = stbtt_FindGlyphIndex((stbtt_fontinfo*)m_info,codepoint);
    }
    stbtt_MakeGlyphBitmap((stbtt_fontinfo*)m_info,(unsigned char*)destination.begin(),destination.dimensions().width,destination.dimensions().height,destination.dimensions().width,m_scale,m_scale,glyph_index);
    return gfx_result::success;
}
uint16_t tt_font::line_height() const {
    return m_line_height;
}
uint16_t tt_font::line_advance() const {
    return m_line_advance;
}
uint16_t tt_font::base_line() const {
    return m_base_line;
}
}