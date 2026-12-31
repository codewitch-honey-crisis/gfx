#include <string.h>

#include <gfx_compression.hpp>
#include <gfx_svg_image.hpp>
#include <ml_reader.hpp>
namespace gfx {
namespace {
using ml::ml_node_type;
using rgba = rgba_pixel<32>;

// ---- names ----
// Names are only ever compared, so they're kept as their hashes (FNV-1a): there are no
// strings to store in flash, or for ids in memory. A switch over names doesn't compile if
// two of them have the same one.

constexpr uint32_t k_hash = 2166136261u;
constexpr uint32_t hash_add(uint32_t h, uint8_t c) { return (h ^ c) * 16777619u; }
constexpr uint32_t hash_of(const char* s) {
    uint32_t h = k_hash;
    while (*s != 0) h = hash_add(h, uint8_t(*s++));
    return h;
}
constexpr bool is_space(int c) { return c == ' ' || (c >= 9 && c <= 13); }
constexpr bool is_digit(int c) { return c >= '0' && c <= '9'; }
constexpr bool is_letter(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
constexpr bool is_name(int c) { return is_letter(c) || is_digit(c) || c == '-' || c == '_' || c >= 128; }
constexpr int to_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
// a tag's, without svg's own prefix
uint32_t hash_tag(const char* s) { return hash_of(strncmp(s, "svg:", 4) == 0 ? s + 4 : s); }

// CSS's color names: each one's hash (see hash_of()), in order, and its color
const uint32_t k_colors[] GFX_PROGMEM = {
    0x011DECBCu, 0x008000u, 0x0340E137u, 0x8FBC8Fu, 0x03E1343Au, 0xFF00FFu, 0x042602EEu, 0xDC143Cu, 0x043CB490u, 0xF5DEB3u, 0x05B72AF6u, 0x483D8Bu,
    0x05BF6449u, 0xFFFF00u, 0x07E34BBCu, 0x00FF00u, 0x0817F94Du, 0x00008Bu, 0x08A71A94u, 0xD8BFD8u, 0x0920E031u, 0xF5FFFAu, 0x09357B30u, 0x87CEFAu,
    0x0BA64A14u, 0x3CB371u, 0x0C376F3Cu, 0x006400u, 0x0D8329FCu, 0xADFF2Fu, 0x0DE1B599u, 0x708090u, 0x15D8C7D5u, 0x708090u, 0x16EE77B1u, 0xFFEBCDu,
    0x17C1A698u, 0xFF69B4u, 0x1A0E44ADu, 0xBA55D3u, 0x1A236609u, 0xB8860Bu, 0x1BDAA4B0u, 0xC71585u, 0x1C96CE4Eu, 0x87CEEBu, 0x1E17DFE8u, 0x663399u,
    0x1E8DB068u, 0x8B008Bu, 0x1ED7A4EAu, 0xFFF8DCu, 0x225E036Du, 0xFFC0CBu, 0x22D8FF1Cu, 0x66CDAAu, 0x23B55208u, 0xD3D3D3u, 0x262562C3u, 0xF0F8FFu,
    0x29F41E26u, 0x696969u, 0x2BBE58FCu, 0xD3D3D3u, 0x30BE372Fu, 0xA52A2Au, 0x31FEB81Au, 0x696969u, 0x3227246Bu, 0xA0522Du, 0x32DB86DFu, 0xE9967Au,
    0x35A2E5C3u, 0xFF6347u, 0x3758C2E0u, 0xF0FFFFu, 0x37AC1D26u, 0xA9A9A9u, 0x38540573u, 0xF5F5DCu, 0x39B3175Fu, 0xFA8072u, 0x3BB34073u, 0x778899u,
    0x3EDCE36Bu, 0xFF8C00u, 0x3FB6B71Au, 0xA9A9A9u, 0x40F480DCu, 0xFF0000u, 0x419E5A8Au, 0x8A2BE2u, 0x42374F95u, 0x00FFFFu, 0x429BB099u, 0xD2691Eu,
    0x43BDDA67u, 0x778899u, 0x45658504u, 0xFFE4B5u, 0x45B473EBu, 0xFFA500u, 0x46AADBDEu, 0xFFF5EEu, 0x480FB75Eu, 0x5F9EA0u, 0x4961533Au, 0x00FFFFu,
    0x4C7A1B8Fu, 0xFFDEADu, 0x4D77512Bu, 0x4B0082u, 0x4EFA960Cu, 0xF08080u, 0x4F9530F7u, 0xFF1493u, 0x51B1437Eu, 0x1E90FFu, 0x54408AC8u, 0x4682B4u,
    0x559A4808u, 0x6495EDu, 0x568F4BA4u, 0x000000u, 0x5CABE370u, 0x00BFFFu, 0x5F247EA7u, 0x32CD32u, 0x6021B659u, 0xEEE8AAu, 0x60605B18u, 0xF0FFF0u,
    0x63E629E8u, 0xFF00FFu, 0x66BC38DDu, 0x7FFF00u, 0x677785B6u, 0xB22222u, 0x699CE1B7u, 0xFFB6C1u, 0x6D9B9752u, 0xFF7F50u, 0x6E32CCF5u, 0x800000u,
    0x6FDD84BCu, 0xB0E0E6u, 0x714B1745u, 0xFFA07Au, 0x71780822u, 0x00FA9Au, 0x719339B9u, 0xF0E68Cu, 0x7495C772u, 0x9400D3u, 0x7538805Au, 0x40E0D0u,
    0x772890E7u, 0x7B68EEu, 0x7B6D57F2u, 0xEE82EEu, 0x7B75476Au, 0xF4A460u, 0x7CACBC39u, 0xBDB76Bu, 0x7FB0E019u, 0x2F4F4Fu, 0x82E33FB4u, 0xFFFAF0u,
    0x82FBF5CDu, 0x0000FFu, 0x835CD3CCu, 0x808000u, 0x848317F2u, 0xFFFAFAu, 0x87A7F255u, 0x2F4F4Fu, 0x8989E5FEu, 0xB0C4DEu, 0x8BB2AB96u, 0x7CFC00u,
    0x8C361729u, 0xFFEFD5u, 0x8E1FEDCCu, 0x98FB98u, 0x9049CD77u, 0x556B2Fu, 0x907D3A11u, 0xDB7093u, 0x93E80076u, 0x6A5ACDu, 0x952635E8u, 0xDEB887u,
    0x97E0985Au, 0xFF4500u, 0x9807620Du, 0xCD5C5Cu, 0x9A6E02FFu, 0x800080u, 0x9B55348Du, 0xFDF5E6u, 0x9C3F19C6u, 0x90EE90u, 0x9CF73498u, 0xD2B48Cu,
    0x9DEA06B6u, 0xFFFFF0u, 0xA0FFF1D1u, 0x000080u, 0xA124F36Bu, 0xFFFFE0u, 0xA3FD7E9Fu, 0x008080u, 0xA60F29BAu, 0x9932CCu, 0xA8543B89u, 0xDAA520u,
    0xA9362F24u, 0x9370DBu, 0xA9DDFD93u, 0xFFFACDu, 0xAA3E3A1Fu, 0xF5F5F5u, 0xACE6BA3Au, 0xDA70D6u, 0xAD8825B7u, 0x2E8B57u, 0xB29019A6u, 0x808080u,
    0xB2F7293Fu, 0xFAFAD2u, 0xB351BDBDu, 0x6B8E23u, 0xB554F920u, 0xC0C0C0u, 0xB6ADB06Bu, 0xDDA0DDu, 0xB6B77908u, 0x9ACD32u, 0xB8EA87D3u, 0x228B22u,
    0xB8F04003u, 0xCD853Fu, 0xB928B3EEu, 0xE6E6FAu, 0xBA9AB39Au, 0x808080u, 0xBFBDF46Cu, 0x4169E1u, 0xC17F9B3Au, 0xFFE4C4u, 0xC370BE3Bu, 0xADD8E6u,
    0xCBDC3F67u, 0x48D1CCu, 0xCC8E0751u, 0x191970u, 0xCC91EFCAu, 0xAFEEEEu, 0xCD4BDDCFu, 0xFAEBD7u, 0xCE7D56BAu, 0x008B8Bu, 0xD57E7BFDu, 0xF8F8FFu,
    0xD591A34Cu, 0xFFF0F5u, 0xD6E414EBu, 0xFAF0E6u, 0xDE020766u, 0xFFFFFFu, 0xE15092FBu, 0xDCDCDCu, 0xE1858ADCu, 0xFFE4E1u, 0xE243E671u, 0x20B2AAu,
    0xE707AADAu, 0x00CED1u, 0xE800849Au, 0x8B4513u, 0xE92D961Du, 0xFFDAB9u, 0xEBD89F5Cu, 0x8B0000u, 0xEC66D793u, 0xFFD700u, 0xF060B994u, 0xE0FFFFu,
    0xF3AA9557u, 0x7FFFD4u, 0xF79B7417u, 0x00FF7Fu, 0xF8D1F5A6u, 0xBC8F8Fu, 0xFDEC2A8Eu, 0x0000CDu,
};

// ---- numbers ----
// As they're read numbers have 20 fraction bits, in 64. What's kept has 16, in 32.

using number = int64_t;
constexpr number k_one = number(1) << 20;
constexpr number k_most = number(1) << 41;  // (so two can be multiplied)
constexpr number limit(number v) { return v > k_most ? k_most : v < -k_most ? -k_most : v; }
constexpr int32_t limit32(int64_t v) { return v > 0x7FFFFFFF ? 0x7FFFFFFF : v < -0x7FFFFFFF ? -0x7FFFFFFF : int32_t(v); }
constexpr int32_t to_16(number v) { return limit32((v + 8) >> 4); }
constexpr number from_16(int32_t v) { return number(v) * 16; }
// (each no bigger than k_most)
number times(number a, number b) { return limit(a * (b >> 20) + ((a * (b & (k_one - 1))) >> 20)); }
number over(number a, number b) { return b == 0 ? 0 : limit(a * k_one / b); }
constexpr number shifted(number v, int up) { return up >= 0 ? v * (number(1) << up) : v >> -up; }
uint8_t to_byte(number v) { return uint8_t(v <= 0 ? 0 : v >= 255 * k_one ? 255 : (v + k_one / 2) >> 20); }

// A transform, as gfx::matrix has it: a to d with 20 fraction bits, e and f with 12, so
// there's room for the translations of a drawing that's scaled down a lot.
struct xform final {
    int32_t a, b, c, d, e, f;
    static constexpr int32_t one = int32_t(1) << 20;
    constexpr xform() : a(one), b(0), c(0), d(one), e(0), f(0) {}
    constexpr xform(number a_, number b_, number c_, number d_, number e_, number f_)
        : a(limit32(a_)), b(limit32(b_)), c(limit32(c_)), d(limit32(d_)), e(limit32(e_ >> 8)), f(limit32(f_ >> 8)) {}
    // this, then rhs
    xform then(const xform& r) const {
        auto sum = [](int32_t u, int32_t p, int32_t v, int32_t q, int32_t more) {
            return limit32((((int64_t(u) * p >> 1) + (int64_t(v) * q >> 1) + (int64_t(1) << 18)) >> 19) + more);
        };
        xform o;
        o.a = sum(a, r.a, b, r.c, 0);
        o.b = sum(a, r.b, b, r.d, 0);
        o.c = sum(c, r.a, d, r.c, 0);
        o.d = sum(c, r.b, d, r.d, 0);
        o.e = sum(e, r.a, f, r.c, r.e);
        o.f = sum(e, r.b, f, r.d, r.f);
        return o;
    }
    uint32_t biggest() const {
        uint32_t m = 0;
        const int32_t terms[] = {a, b, c, d};
        for (int32_t v : terms) m = math::uabs(v) > m ? math::uabs(v) : m;
        return m;
    }
    bool operator==(const xform& r) const { return a == r.a && b == r.b && c == r.c && d == r.d && e == r.e && f == r.f; }
};

enum struct unit : uint8_t { user, percent, em, ex };
struct length final {
    number value;
    unit in;
};
enum struct axis : uint8_t { x, y, both };

// ---- styles ----

enum struct paint_kind : uint8_t { none, flat, current, server };
struct paint_value final {
    paint_kind kind;
    paint_kind otherwise;  // a server's, when it isn't there
    rgba flat;
    uint32_t server;
};
enum struct anchor : uint8_t { start, middle, end };
constexpr size_t k_dashes = 8;

struct clip_path;
// what an element hands down to those inside it
struct style final {
    xform place;
    uint32_t tag;
    paint_value fill, line;
    rgba current, stop;
    uint8_t opacity, fill_opacity, line_opacity, stop_opacity;
    int32_t width, miter, dash_offset;  // 16 fraction bits, as all of these
    int32_t dashes[k_dashes];
    uint8_t dash_count;
    line_cap cap;
    line_join join;
    fill_rule rule, clip_rule;
    const clip_path* clip;  // or null: the last one named
    xform clip_place;       // of what named it
    int32_t font_size, spacing;
    uint32_t family;
    uint16_t weight;
    anchor where;
    bool italic, none, invisible, preserve;
    style()
        : place(), tag(0), fill{paint_kind::flat, paint_kind::none, rgba(0, 0, 0, 255), 0}, line{paint_kind::none, paint_kind::none, rgba(0, 0, 0, 255), 0}, current(0, 0, 0, 255),
          stop(0, 0, 0, 255), opacity(255), fill_opacity(255), line_opacity(255), stop_opacity(255), width(65536), miter(int32_t(4) * 65536), dash_offset(0), dashes{}, dash_count(0),
          cap(line_cap::butt), join(line_join::miter), rule(fill_rule::non_zero), clip_rule(fill_rule::non_zero), clip(nullptr), clip_place(), font_size(int32_t(16) * 65536), spacing(0), family(0), weight(400), where(anchor::start), italic(false),
          none(false), invisible(false), preserve(false) {}
};
// where a property came from: each beats the ones before
enum struct origin : uint8_t { inherited, attribute, tag, name, id, element };
enum property : uint8_t {
    p_fill, p_fill_opacity, p_fill_rule, p_stroke, p_stroke_opacity, p_width, p_cap, p_join, p_miter, p_dashes, p_dash_offset, p_opacity, p_color, p_stop, p_stop_opacity, p_display,
    p_visibility, p_font_size, p_family, p_weight, p_slant, p_anchor, p_spacing, p_clip, p_clip_rule, p_count
};
// the lengths an element can have
enum slot : uint8_t { s_x, s_y, s_width, s_height, s_rx, s_ry, s_r, s_cx, s_cy, s_x1, s_y1, s_x2, s_y2, s_fx, s_fy, s_fr, s_dx, s_dy, s_offset, s_count };
enum gradient_flags : uint8_t { g_units = 1, g_spread = 2, g_transform = 4, g_clip_units = 8 };

// an element's own, while its attributes are read
struct element final {
    uint32_t tag, id, link, clip;
    const vector_picture* image;
    uint32_t names[8];  // its classes
    uint8_t name_count;
    origin from[p_count];
    uint8_t opacity;
    xform own;
    length at[s_count];
    uint32_t has;  // a bit for each of at
    number box[4];
    bool has_box, stretch, slice;
    uint8_t align_x, align_y;  // 0 to 2
    uint8_t set;               // gradient_flags
    bool user_units;
    spread_method spread;
    bool shaped;  // the shape has been started
    explicit element(uint32_t tag_)
        : tag(tag_), id(0), link(0), clip(0), image(nullptr), names{}, name_count(0), from{}, opacity(255), own(), at{}, has(0), box{}, has_box(false), stretch(false), slice(false), align_x(1), align_y(1), set(0),
          user_units(false), spread(spread_method::pad), shaped(false) {}
    bool given(slot s) const { return (has >> s & 1u) != 0; }
};

// ---- what's remembered ----

struct block final {  // comes before each thing kept until the draw ends
    block* next;
    uint64_t size;  // (64 bits so that what follows is aligned for them)
};
struct rule final {
    rule* next;
    uint32_t tag, name, id;  // 0: any
    const char* text;
    uint32_t size;
};
struct gradient final {
    gradient* next;
    uint32_t id, link;
    bool radial, user_units;
    uint8_t set;
    spread_method spread;
    xform own;
    uint32_t has;
    length at[6];  // x1 y1 x2 y2, or cx cy r fx fy fr
    gradient_stop<rgba>* stops;
    uint32_t stop_count;
};
struct clip_path final {
    clip_path* next;
    uint32_t id;
    geometry shape;
    xform own;  // to the coordinates of what names it
    int fineness;
    fill_rule rule;
    bool any;
};
template <typename T>
struct list final {
    T* items = nullptr;
    uint32_t count = 0, room = 0;
    bool add(allocator& a, const T& value) {
        if (count == room) {
            const uint32_t more = room == 0 ? (sizeof(T) > 16 ? 4u : 64u) : room * 2u;
            T* const p = items == nullptr ? allocate_array<T>(a, more) : reallocate_array(a, items, room, more);
            if (p == nullptr) return false;
            items = p;
            room = more;
        }
        new (helpers::place{items + count}) T(value);
        ++count;
        return true;
    }
    void release(allocator& a) {
        if (items != nullptr) deallocate_array(a, items, room);
        items = nullptr;
        count = room = 0;
    }
};

// The file through a buffer. Passages it's been told of (fonts that are already in memory)
// are jumped over.
class tape final : public stream {
    stream* m_in;
    uint32_t m_at, m_filled;
    uint32_t m_end;  // the position after the buffer
    uint8_t m_buffer[GFX_STREAM_BUFFER_SIZE];
    bool fill() {
        size_t n = sizeof(m_buffer);
        for (uint32_t i = 0; i < jump_count; ++i) {
            if (jumps[i].from == m_end && jumps[i].to > m_end) {
                m_end = jumps[i].to;
                if (m_in->seek((long long)(m_end)) != m_end) return false;
            }
        }
        for (uint32_t i = 0; i < jump_count; ++i) {
            if (jumps[i].from > m_end && jumps[i].from - m_end < n) n = size_t(jumps[i].from - m_end);
        }
        m_at = 0;
        m_filled = uint32_t(m_in->read(m_buffer, n));
        m_end += m_filled;
        return m_filled != 0;
    }

   public:
    struct jump final {
        uint32_t from, to;
    };
    const jump* jumps;
    uint32_t jump_count;
    tape(stream& in, uint32_t from) : m_in(&in), m_at(0), m_filled(0), m_end(from), m_buffer(), jumps(nullptr), jump_count(0) { resume(); }
    // after something else has read the stream
    void resume() { (void)m_in->seek((long long)(m_end)); }
    uint32_t position() const { return m_end - (m_filled - m_at); }
    int getch() override { return m_at < m_filled || fill() ? m_buffer[m_at++] : -1; }
    size_t read(uint8_t* out_coverage, size_t size) override {
        size_t n = 0;
        for (int c; n < size && (c = getch()) >= 0;) out_coverage[n++] = uint8_t(c);
        return n;
    }
    int putch(int) override { return -1; }
    size_t write(const uint8_t*, size_t) override { return 0; }
    unsigned long long seek(long long, io::seek_origin) override { return position(); }
    io::stream_caps caps() const override {
        io::stream_caps c;
        c.read = 1;
        c.write = 0;
        c.seek = 0;
        return c;
    }
};

// the box around a shape's lines, 24.8
struct extent final {
    int32_t x1, y1, x2, y2;
    bool any;
    void add(int32_t x, int32_t y) {
        if (!any) {
            x1 = x2 = x;
            y1 = y2 = y;
            any = true;
        }
        if (x < x1) x1 = x;
        if (x > x2) x2 = x;
        if (y < y1) y1 = y;
        if (y > y2) y2 = y;
    }
    bool line(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
        add(ax, ay);
        add(bx, by);
        return true;
    }
};
// a glyph into a geometry
struct glyph_pen final : vector_outline_sink {
    geometry& to;
    int32_t scale;  // a font unit in geometry units, 16.16
    int32_t ox, oy;
    gfx_result status;
    glyph_pen(geometry& to_, int32_t scale_, int32_t x, int32_t y) : to(to_), scale(scale_), ox(x), oy(y), status(gfx_result::success) {}
    fixed24_8 px(int32_t v) const { return at(int64_t(v) * scale, ox); }
    fixed24_8 py(int32_t v) const { return at(-int64_t(v) * scale, oy); }
    static fixed24_8 at(int64_t v, int32_t from) {
        const int64_t r = ((v + 32768) >> 16) + from;
        constexpr int32_t most = helpers::geometry_limit;
        return fixed24_8::from_raw(r > most ? most : r < -most ? -most : int32_t(r));
    }
    bool keep(gfx_result r) {
        status = r;
        return r == gfx_result::success;
    }
    bool move(int32_t x, int32_t y) override { return keep(to.close()) && keep(to.move_to(px(x), py(y))); }
    bool line(int32_t x, int32_t y) override { return keep(to.line_to(px(x), py(y))); }
    bool quad(int32_t x1, int32_t y1, int32_t x, int32_t y) override { return keep(to.quad_to(px(x1), py(y1), px(x), py(y))); }
    bool cubic(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x, int32_t y) override {
        return keep(to.cubic_to(px(x1), py(y1), px(x2), py(y2), px(x), py(y)));
    }
};
int base64_value(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (is_digit(c)) return c - '0' + 52;
    return c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}
// a file inside the file, unpacked from its base64
struct embedded {
    uint8_t* data;
    size_t size, room;
    tape::jump where;  // what's nothing but base64
    allocator* alloc;
    const_buffer_stream in;
    explicit embedded(allocator& a) : data(nullptr), size(0), room(0), where{0, 0}, alloc(&a), in(nullptr, 0) {}
    embedded(const embedded&) = delete;
    embedded& operator=(const embedded&) = delete;
    bool resize(size_t bytes) {
        uint8_t* const p = data == nullptr ? allocate_array<uint8_t>(*alloc, bytes) : reallocate_array(*alloc, data, room, bytes);
        if (p == nullptr) return false;
        data = p;
        room = bytes;
        return true;
    }
    // what it didn't need
    void trim() {
        if (size != 0 && size < room) (void)resize(size);
        in.set(data, size);
    }
    void release() {
        if (data != nullptr) deallocate_array(*alloc, data, room);
        data = nullptr;
        size = room = 0;
    }
};
template <typename T>
void destroy_all(T*& first) {
    while (first != nullptr) {
        T* const next = first->next;
        T::destroy(first);
        first = next;
    }
}
// where in the file something that's used is
struct target final {
    uint32_t id;
    bool found;
    text_location at;
};
}  // namespace

// an embedded font
struct svg_image_decoder::face final : embedded {
    face* next;
    uint32_t family;
    uint16_t weight;
    bool italic;
    const helpers::svg_fonts* kind;  // what opened it, or null
    helpers::svg_font font;
    explicit face(allocator& a) : embedded(a), next(nullptr), family(0), weight(400), italic(false), kind(nullptr), font() {}
    static void destroy(face* f) {
        allocator& a = *f->alloc;
        if (f->kind != nullptr) f->kind->close(f->font, a);
        f->release();
        f->~face();
        a.deallocate(a.state, f, sizeof(face));
    }
};
// an embedded image. One that couldn't be read is kept without its data, so it isn't tried again
struct svg_image_decoder::photo final : embedded {
    photo* next;
    uint32_t at;  // where its href starts in the file
    const helpers::svg_images* kind;
    vector_picture* picture;
    photo(allocator& a, const helpers::svg_images* k, uint32_t position) : embedded(a), next(nullptr), at(position), kind(k), picture(nullptr) {}
    static void destroy(photo* f) {
        allocator& a = *f->alloc;
        if (f->picture != nullptr) f->kind->close(f->picture, a);
        f->release();
        f->~photo();
        a.deallocate(a.state, f, sizeof(photo));
    }
};
struct svg_image_decoder::links final {
    list<target> items;
};

// one pass over the file
struct svg_image_decoder::run final {
    enum struct from : uint8_t { nowhere, attribute, content, memory };
    enum struct outcome : uint8_t { bad, good, unknown };
    // what text waits to be placed: some of it, in one style
    struct piece final {
        style how;
        uint32_t start, end;
        number dx, dy;
    };

    const svg_image_decoder& d;
    vector_image_sink* sink;
    allocator& alloc;
    // The file, from the start or from an element that's used
    struct reader final {
        tape in;
        ml::ml_reader_ex<64> markup;
        text_location base;  // of its start
        reader(stream& file, const text_location& from) : in(file, uint32_t(from.byte_position)), markup(&in), base(from) {}
    };
    reader first;
    reader* now_reading;
    gfx_result status;  // the first thing that went wrong

    // the value being read: one of the markup's, or text from memory
    from source;
    const char* p;
    const char* p_end;  // memory's
    bool half_unit;     // a number took an e that turned out to start em or ex

    list<style> styles;
    block* kept;
    rule* rules;
    rule* last_rule;
    gradient* gradients;
    list<gradient_stop<rgba>> stops;
    list<char> chars;
    list<piece> pieces;
    list<tape::jump> jumps;
    face* fresh;  // the font being read
    photo* fresh_photo;
    clip_path* clips;
    clip_path* clipping;  // the one being read
    const clip_path* clipped;  // the last the sink was told, and where
    xform clipped_place;
    uint32_t replays;

    element e;
    number view_width, view_height;  // what percentages are of
    uint32_t side;                   // the picture's longer

    geometry shape;
    int fineness;  // the shape's units are the element's, doubled so many times
    xform placed;  // the last the sink was told
    int placed_fineness;
    bool any_placed;

    // text
    number pen_x, pen_y;
    const face* pen_face;  // and the last glyph's, for kerning
    uint32_t pen_glyph;
    int32_t pen_size;
    bool spaced, space_due;

    // the paint in use
    linear_gradient<rgba> linear;
    radial_gradient<rgba> radial;
    fixed24_8 dash[k_dashes];

    run(const svg_image_decoder& decoder, vector_image_sink* out)
        : d(decoder), sink(out), alloc(*decoder.m_alloc), first(*decoder.m_stream, text_location(1, 1, 0, 0)), now_reading(&first), status(gfx_result::success), source(from::nowhere), p(""), p_end(nullptr), half_unit(false),
          styles(), kept(nullptr), rules(nullptr), last_rule(nullptr), gradients(nullptr), stops(), chars(), pieces(), jumps(), fresh(nullptr), fresh_photo(nullptr), clips(nullptr), clipping(nullptr), clipped(nullptr), clipped_place(), replays(0), e(0), view_width(0), view_height(0),
          side(1), shape(*decoder.m_alloc), fineness(0), placed(), placed_fineness(0), any_placed(false), pen_x(0), pen_y(0), pen_face(nullptr), pen_glyph(0), pen_size(0), spaced(true),
          space_due(false), linear({}, nullptr, 0), radial({}, 0, nullptr, 0), dash{} {}
    run(const run&) = delete;
    run& operator=(const run&) = delete;
    ~run() {
        if (fresh != nullptr) face::destroy(fresh);
        if (fresh_photo != nullptr) photo::destroy(fresh_photo);
        for (clip_path* c = clips; c != nullptr; c = c->next) c->shape.~geometry();
        while (kept != nullptr) {
            block* const next = kept->next;
            alloc.deallocate(alloc.state, kept, size_t(kept->size));
            kept = next;
        }
        styles.release(alloc);
        stops.release(alloc);
        chars.release(alloc);
        pieces.release(alloc);
        jumps.release(alloc);
    }

    // ---- results ----

    bool fail(gfx_result r) {
        if (status == gfx_result::success) status = r;
        return false;
    }
    bool keep(gfx_result r) { return r == gfx_result::success || fail(r); }
    // a place in what a reader has read, in the file
    static text_location located(const text_location& at, const text_location& base) {
        return text_location(base.line + at.line - 1, at.line == 1 ? base.column + at.column - 1 : at.column, base.position + at.position, base.byte_position + at.byte_position);
    }
    // something in the file that can't be read, at the next character of the value or at
    // the start of what the markup is on
    bool wrong(gfx_result r = gfx_result::invalid_format) {
        if (status != gfx_result::success) return false;
        note();
        return fail(r);
    }
    // where that is, for error_location(): the first, when it carries on after them
    void note() {
        if (d.m_failed) return;
        text_location at = located(markup().location(), now_reading->base);
        if ((source == from::attribute || source == from::content) && markup().has_content()) {
            for (const char* c = markup().value(); c < p; ++c) {
                ++at.byte_position;
                if ((uint8_t(*c) & 0xC0u) == 0x80u) continue;
                ++at.position;
                ++at.column;
                if (*c == '\n') {
                    ++at.line;
                    at.column = 1;
                }
            }
        }
        d.m_location = at;
        d.m_failed = true;
    }
    void* remember(size_t size) {
        static_assert(alignof(rule) <= alignof(block) && alignof(gradient) <= alignof(block) && alignof(gradient_stop<rgba>) <= alignof(block) && alignof(clip_path) <= alignof(block), "a block's contents follow it");
        const size_t all = sizeof(block) + size;
        void* const m = alloc.allocate(alloc.state, all, alignof(block));
        if (m == nullptr) {
            (void)fail(gfx_result::out_of_memory);
            return nullptr;
        }
        kept = new (helpers::place{m}) block{kept, all};
        return kept + 1;
    }

    // ---- markup ----

    ml::ml_reader_ex<64>& markup() const { return now_reading->markup; }
    ml_node_type node() const { return markup().node_type(); }
    bool next() {
        if (status != gfx_result::success) return false;
        // (the file can't end before its svg does)
        if (!markup().read() || int(node()) < 0 || node() == ml_node_type::eof) {
            source = from::nowhere;
            return wrong();
        }
        return true;
    }
    // past the rest of an element, to its end
    bool skip_rest() {
        source = from::nowhere;
        for (int depth = 0; status == gfx_result::success;) {
            if (node() == ml_node_type::element) ++depth;
            if (node() == ml_node_type::element_end && depth-- == 0) return true;
            if (!next()) return false;
        }
        return false;
    }
    bool skip_element() { return next() && skip_rest() && next(); }

    // ---- a value's characters ----

    bool more() {
        if (source == from::attribute) {
            if (node() == ml_node_type::attribute_content && next() && node() == ml_node_type::attribute_content) {
                p = markup().value();
                return true;
            }
        } else if (source == from::content) {
            while (next()) {
                if (node() == ml_node_type::content) {
                    p = markup().value();
                    return true;
                }
                if (node() == ml_node_type::element || node() == ml_node_type::element_end) break;
            }
        }
        source = from::nowhere;
        p = "";
        return false;
    }
    // the character p is on, or -1 past the end
    int now() {
        if (source == from::memory) return p < p_end ? uint8_t(*p) : -1;
        while (*p == 0) {
            if (source == from::nowhere || !more()) return -1;
        }
        return uint8_t(*p);
    }
    int take() {
        const int c = now();
        if (c >= 0) ++p;
        return c;
    }
    bool take_if(int c) {
        if (now() != c) return false;
        ++p;
        return true;
    }
    // spaces, and a style sheet's comments
    void space() {
        for (int c; (c = now()) >= 0; ++p) {
            if (is_space(c)) continue;
            if (c != '/' || source == from::attribute) return;
            ++p;
            if (now() != '*') continue;
            ++p;
            for (int before = 0; (c = now()) >= 0 && !(before == '*' && c == '/'); ++p) before = c;
            if (c < 0) return;
        }
    }
    void comma() {
        space();
        if (take_if(',')) space();
    }
    // a name's hash, or 0 if there isn't one here
    uint32_t name(bool lower) {
        uint32_t h = 0;
        for (int c; is_name(c = now()); ++p) h = hash_add(h == 0 ? k_hash : h, uint8_t(lower ? to_lower(c) : c));
        return h;
    }
    uint32_t keyword() {
        space();
        return name(true);
    }
    // the rest of a property's value
    void skip_value() {
        int depth = 0, quote = 0;
        for (int c; (c = now()) >= 0; ++p) {
            if (quote != 0) {
                if (c == quote) quote = 0;
                continue;
            }
            if (depth == 0 && (c == ';' || c == '}')) return;
            if (c == '"' || c == '\'') quote = c;
            if (c == '(') ++depth;
            if (c == ')' && depth != 0) --depth;
        }
    }

    // ---- numbers ----

    // a number, from the character it's on; false and nothing taken but a sign or a point if it isn't one
    bool digits(number* out_value) {
        const bool minus = now() == '-';
        if (minus || now() == '+') ++p;
        constexpr uint32_t most = uint32_t(1) << 21;
        uint32_t whole = 0, part = 0, unit_of = 100000;
        bool any = false;
        for (int c; is_digit(c = now()); ++p) {
            any = true;
            whole = whole >= most ? most : whole * 10u + uint32_t(c - '0');
        }
        if (take_if('.')) {
            for (int c; is_digit(c = now()); ++p) {
                any = true;
                part += uint32_t(c - '0') * unit_of;
                unit_of /= 10u;
            }
        }
        if (!any) return false;
        // (millionths, by 2^44 / 10^6, so there's no division)
        number v = number(whole > most ? most : whole) * k_one + number((uint64_t(part) * 17592186u + (uint32_t(1) << 23)) >> 24);
        half_unit = false;
        if (now() == 'e' || now() == 'E') {
            ++p;
            int c = now();
            const bool down = c == '-';
            if (down || c == '+') {
                ++p;
                if (!is_digit(now())) return false;
            }
            if (is_digit(now())) {
                int n = 0;
                for (; is_digit(c = now()); ++p) n = n > 99 ? n : n * 10 + (c - '0');
                for (; n > 0 && v != 0; --n) v = down ? v / 10 : limit(v * 10);
            } else {
                half_unit = true;
            }
        }
        *out_value = minus ? -v : v;
        return true;
    }
    // one that nothing can follow but the next, or the end
    bool plain(number* out_value) {
        space();
        return digits(out_value) && !half_unit;
    }
    // a number and its unit. Physical ones and absolute ones come to pixels
    bool a_length(length* out_length) {
        space();
        if (!digits(&out_length->value)) return false;
        out_length->in = unit::user;
        if (half_unit) {
            half_unit = false;
            const uint32_t u = name(true);
            out_length->in = u == hash_of("m") ? unit::em : unit::ex;
            return u == hash_of("m") || u == hash_of("x");
        }
        if (take_if('%')) {
            out_length->in = unit::percent;
            return true;
        }
        if (!is_letter(now())) return true;
        const number v = out_length->value;
        const int dots = d.m_dpi;
        switch (name(true)) {
            case hash_of("px"): break;
            case hash_of("pt"): out_length->value = limit(v * dots / 72); break;
            case hash_of("pc"): out_length->value = limit(v * dots / 6); break;
            case hash_of("mm"): out_length->value = limit(v * dots * 5 / 127); break;
            case hash_of("cm"): out_length->value = limit(v * dots * 50 / 127); break;
            case hash_of("q"): out_length->value = limit(v * dots * 5 / 508); break;
            case hash_of("in"): out_length->value = limit(v * dots); break;
            case hash_of("rem"): out_length->value = limit(v * 16); break;
            default: return false;
        }
        return true;
    }
    number resolve(const length& l, axis which) {
        switch (l.in) {
            case unit::em: return times(l.value, from_16(top().font_size));
            case unit::ex: return times(l.value, from_16(top().font_size)) / 2;
            case unit::percent: return times(l.value, which == axis::x ? view_width : which == axis::y ? view_height : diagonal()) / 100;
            default: return l.value;
        }
    }
    number diagonal() const {
        // (squares of 2^30 at most)
        const uint64_t w = uint64_t(view_width >> 11), h = uint64_t(view_height >> 11);
        return number(math::isqrt((w * w + h * h) / 2)) << 11;
    }
    bool a_width(int32_t* out_values) {
        length l;
        if (!a_length(&l)) return false;
        *out_values = to_16(resolve(l, axis::both));
        return true;
    }
    // 0 to 1, or a percentage
    bool fraction(uint8_t* out_coverage) {
        number v;
        if (!plain(&v)) return false;
        *out_coverage = take_if('%') ? to_byte(v * 255 / 100) : to_byte(v * 255);
        return true;
    }

    // ---- colors ----

    outcome a_color(rgba* out_color) {
        space();
        if (take_if('#')) {
            uint32_t v = 0;
            int n = 0;
            for (int c; n < 9; ++p, ++n) {
                c = to_lower(now());
                if (!is_digit(c) && !(c >= 'a' && c <= 'f')) break;
                v = v << 4 | uint32_t(is_digit(c) ? c - '0' : c - 'a' + 10);
            }
            if (n == 3) v = v << 4 | 15u;
            if (n == 6) v = v << 8 | 255u;
            if (n == 3 || n == 4) {
                *out_color = rgba(uint8_t((v >> 12 & 15u) * 17u), uint8_t((v >> 8 & 15u) * 17u), uint8_t((v >> 4 & 15u) * 17u), uint8_t((v & 15u) * 17u));
                return outcome::good;
            }
            if (n != 6 && n != 8) return outcome::bad;
            *out_color = rgba(uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v));
            return outcome::good;
        }
        return color_named(name(true), out_color);
    }
    outcome color_named(uint32_t h, rgba* out_color) {
        if (h == 0) return outcome::bad;
        const bool hsl = h == hash_of("hsl") || h == hash_of("hsla");
        if ((hsl || h == hash_of("rgb") || h == hash_of("rgba")) && take_if('(')) return color_parts(hsl, out_color) ? outcome::good : outcome::bad;
        if (h == hash_of("transparent")) {
            *out_color = rgba(0, 0, 0, 0);
            return outcome::good;
        }
        uint32_t lo = 0, hi = sizeof(k_colors) / sizeof(k_colors[0]) / 2;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (GFX_TABLE_AT(k_colors, mid * 2) < h) lo = mid + 1; else hi = mid;
        }
        if (lo == sizeof(k_colors) / sizeof(k_colors[0]) / 2 || GFX_TABLE_AT(k_colors, lo * 2) != h) return outcome::unknown;
        const uint32_t v = GFX_TABLE_AT(k_colors, lo * 2 + 1);
        *out_color = rgba(uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), 255);
        return outcome::good;
    }
    // rgb() and hsl()'s, after the parenthesis
    bool color_parts(bool hsl, rgba* out_color) {
        uint8_t c[4] = {0, 0, 0, 255};
        int32_t hue = 0;
        for (int i = 0;; ++i) {
            number v;
            if (i == 4 || !plain(&v)) return false;
            if (hsl && i == 0) {
                (void)name(true);  // (deg)
                constexpr int32_t turn = int32_t(360) * 256;
                hue = int32_t((v >> 12) % turn);
                if (hue < 0) hue += turn;
            } else if (take_if('%') || (hsl && i < 3)) {
                c[i] = to_byte(v * 255 / 100);
            } else {
                c[i] = to_byte(i == 3 ? v * 255 : v);
            }
            space();
            if (take_if(')')) {
                if (i < 2) return false;
                break;
            }
            if (!take_if(',')) (void)take_if('/');
        }
        if (hsl) {
            const int32_t s = c[1], l = c[2], chroma = (255 - (math::abs)(2 * l - 255)) * s / 255, sixth = int32_t(60) * 256, sector = hue / sixth, within = hue % (2 * sixth);
            const int32_t x = chroma * (sixth - (math::abs)(within - sixth)) / sixth, m = l - chroma / 2;
            const int32_t r = sector == 0 || sector == 5 ? chroma : sector == 1 || sector == 4 ? x : 0;
            const int32_t g = sector == 1 || sector == 2 ? chroma : sector == 0 || sector == 3 ? x : 0;
            const int32_t b = sector == 3 || sector == 4 ? chroma : sector == 2 || sector == 5 ? x : 0;
            for (int i = 0; i < 3; ++i) c[i] = uint8_t(math::clamp<int32_t>((i == 0 ? r : i == 1 ? g : b) + m, 0, 255));
        }
        *out_color = rgba(c[0], c[1], c[2], c[3]);
        return true;
    }
    // the id in url(#id), after the parenthesis; 0 for one that isn't in this file
    bool reference(uint32_t* out_values) {
        space();
        const int quote = now() == '"' || now() == '\'' ? take() : 0;
        uint32_t h = 0;
        if (take_if('#')) h = k_hash;
        for (int c; (c = now()) >= 0 && c != (quote != 0 ? quote : ')'); ++p) {
            if (h != 0) h = hash_add(h, uint8_t(c));
        }
        *out_values = h;
        if (quote != 0) (void)take();
        space();
        return take_if(')');
    }
    bool a_paint(paint_value* out) {
        space();
        if (now() == '#') {
            out->kind = paint_kind::flat;
            return a_color(&out->flat) == outcome::good;
        }
        const uint32_t h = name(true);
        if (h == 0) return false;
        if (h == hash_of("none")) {
            out->kind = paint_kind::none;
            return true;
        }
        if (h == hash_of("currentcolor")) {
            out->kind = paint_kind::current;
            return true;
        }
        if (h == hash_of("url") && take_if('(')) {
            paint_value v{paint_kind::server, paint_kind::none, rgba(), 0};
            if (!reference(&v.server)) return false;
            space();
            const int c = now();
            if (c == '#' || is_letter(c)) {
                paint_value o{paint_kind::none, paint_kind::none, rgba(), 0};
                if (!a_paint(&o)) return false;
                v.otherwise = o.kind;
                v.flat = o.flat;
            }
            *out = v;
            return true;
        }
        rgba c;
        const outcome r = color_named(h, &c);
        if (r == outcome::good) {
            out->kind = paint_kind::flat;
            out->flat = c;
        }
        // (inherit, var(), and what later versions add: what it had)
        return r != outcome::bad;
    }

    // ---- properties ----

    style& top() { return styles.items[styles.count - 1]; }
    bool a_property(uint32_t h, origin o) {
        style& s = top();
        property which;
        switch (h) {
            case hash_of("fill"): which = p_fill; break;
            case hash_of("fill-opacity"): which = p_fill_opacity; break;
            case hash_of("fill-rule"): which = p_fill_rule; break;
            case hash_of("stroke"): which = p_stroke; break;
            case hash_of("stroke-opacity"): which = p_stroke_opacity; break;
            case hash_of("stroke-width"): which = p_width; break;
            case hash_of("stroke-linecap"): which = p_cap; break;
            case hash_of("stroke-linejoin"): which = p_join; break;
            case hash_of("stroke-miterlimit"): which = p_miter; break;
            case hash_of("stroke-dasharray"): which = p_dashes; break;
            case hash_of("stroke-dashoffset"): which = p_dash_offset; break;
            case hash_of("opacity"): which = p_opacity; break;
            case hash_of("color"): which = p_color; break;
            case hash_of("stop-color"): which = p_stop; break;
            case hash_of("stop-opacity"): which = p_stop_opacity; break;
            case hash_of("display"): which = p_display; break;
            case hash_of("visibility"): which = p_visibility; break;
            case hash_of("font-size"): which = p_font_size; break;
            case hash_of("font-family"): which = p_family; break;
            case hash_of("font-weight"): which = p_weight; break;
            case hash_of("font-style"): which = p_slant; break;
            case hash_of("text-anchor"): which = p_anchor; break;
            case hash_of("letter-spacing"): which = p_spacing; break;
            case hash_of("clip-path"): which = p_clip; break;
            case hash_of("clip-rule"): which = p_clip_rule; break;
            case hash_of("font"): return a_font(o);
            default: return true;
        }
        if (o < e.from[which]) return true;
        e.from[which] = o;
        space();
        if (which != p_fill && which != p_stroke && which != p_color && which != p_stop && which != p_family && which != p_clip && is_letter(now())) return a_keyword(which, name(true));
        switch (which) {
            case p_fill: return a_paint(&s.fill);
            case p_stroke: return a_paint(&s.line);
            case p_fill_opacity: return fraction(&s.fill_opacity);
            case p_stroke_opacity: return fraction(&s.line_opacity);
            case p_stop_opacity: return fraction(&s.stop_opacity);
            case p_opacity: return fraction(&e.opacity);
            case p_width: return a_width(&s.width);
            case p_dash_offset: return a_width(&s.dash_offset);
            case p_spacing: return a_width(&s.spacing);
            case p_miter: {
                number v;
                if (!plain(&v)) return false;
                s.miter = to_16(v);
                return true;
            }
            case p_dashes: return some_dashes(s);
            case p_color: return a_color(&s.current) != outcome::bad;
            case p_stop: {
                rgba c;
                const uint32_t w = now() == '#' ? 0 : name(true);
                const outcome r = w == hash_of("currentcolor") ? (c = s.current, outcome::good) : w == 0 ? a_color(&c) : color_named(w, &c);
                if (r == outcome::good) s.stop = c;
                return r != outcome::bad;
            }
            case p_font_size: {
                length l;
                if (!a_length(&l)) return false;
                // (a percentage is the parent's)
                s.font_size = to_16(l.in == unit::percent ? times(l.value, from_16(s.font_size)) / 100 : resolve(l, axis::both));
                return true;
            }
            case p_family: a_family(s); return true;
            case p_clip:
                // (none, and shapes in CSS, which it doesn't know)
                e.clip = 0;
                return name(true) != hash_of("url") || (take_if('(') && reference(&e.clip));
            case p_weight: {
                number v;
                if (!plain(&v)) return false;
                s.weight = uint16_t(math::clamp<number>(v >> 20, 1, 1000));
                return true;
            }
            default: return false;
        }
    }
    // (ones that aren't known leave what it had)
    bool a_keyword(property which, uint32_t w) {
        style& s = top();
        switch (which) {
            case p_fill_rule:
                if (w == hash_of("evenodd")) s.rule = fill_rule::even_odd;
                if (w == hash_of("nonzero")) s.rule = fill_rule::non_zero;
                break;
            case p_clip_rule:
                if (w == hash_of("evenodd")) s.clip_rule = fill_rule::even_odd;
                if (w == hash_of("nonzero")) s.clip_rule = fill_rule::non_zero;
                break;
            case p_cap:
                if (w == hash_of("butt")) s.cap = line_cap::butt;
                if (w == hash_of("round")) s.cap = line_cap::round;
                if (w == hash_of("square")) s.cap = line_cap::square;
                break;
            case p_join:
                if (w == hash_of("miter")) s.join = line_join::miter;
                if (w == hash_of("round")) s.join = line_join::round;
                if (w == hash_of("bevel")) s.join = line_join::bevel;
                break;
            case p_dashes:
                if (w == hash_of("none")) s.dash_count = 0;
                break;
            case p_spacing:
                if (w == hash_of("normal")) s.spacing = 0;
                break;
            case p_display:
                if (w == hash_of("none")) s.none = true;
                break;
            case p_visibility:
                if (w == hash_of("visible")) s.invisible = false;
                if (w == hash_of("hidden") || w == hash_of("collapse")) s.invisible = true;
                break;
            case p_font_size: {
                static const struct {
                    uint32_t name;
                    uint8_t pixels;
                } sizes[] = {{hash_of("xx-small"), 9}, {hash_of("x-small"), 10}, {hash_of("small"), 13}, {hash_of("medium"), 16}, {hash_of("large"), 18}, {hash_of("x-large"), 24}, {hash_of("xx-large"), 32}};
                for (const auto& n : sizes) {
                    if (w == n.name) s.font_size = int32_t(n.pixels) * 65536;
                }
                break;
            }
            case p_weight:
                if (w == hash_of("normal")) s.weight = 400;
                if (w == hash_of("bold")) s.weight = 700;
                if (w == hash_of("bolder")) s.weight = s.weight < 350 ? 400 : s.weight < 550 ? 700 : 900;
                if (w == hash_of("lighter")) s.weight = s.weight < 550 ? 100 : s.weight < 750 ? 400 : 700;
                break;
            case p_slant:
                if (w == hash_of("normal")) s.italic = false;
                if (w == hash_of("italic") || w == hash_of("oblique")) s.italic = true;
                break;
            case p_anchor:
                if (w == hash_of("start")) s.where = anchor::start;
                if (w == hash_of("middle")) s.where = anchor::middle;
                if (w == hash_of("end")) s.where = anchor::end;
                break;
            default: break;
        }
        return true;
    }
    bool some_dashes(style& s) {
        uint8_t n = 0;
        bool any = false;
        for (space(); now() >= 0 && now() != ';' && now() != '}' && now() != '!'; comma()) {
            length l;
            if (!a_length(&l)) return false;
            const int32_t v = to_16(resolve(l, axis::both));
            if (v < 0) return false;
            any = any || v != 0;
            if (n < k_dashes) s.dashes[n++] = v;
        }
        s.dash_count = any ? n : uint8_t(0);
        return n != 0;
    }
    // One of a list of families: quotes off, in lowercase. 0 if there isn't one
    uint32_t family_name() {
        space();
        const int quote = now() == '"' || now() == '\'' ? take() : 0;
        uint32_t h = 0;
        bool gap = false;
        for (int c; (c = now()) >= 0; ++p) {
            if (quote != 0 ? c == quote : c == ',' || c == ';' || c == '}' || c == '!') break;
            if (is_space(c)) {
                gap = h != 0;
                continue;
            }
            if (gap) h = hash_add(h, ' ');
            gap = false;
            h = hash_add(h == 0 ? k_hash : h, uint8_t(to_lower(c)));
        }
        if (quote != 0) {
            (void)take();
            space();
        }
        return h;
    }
    // the first of its families that's here
    void a_family(style& s) {
        s.family = 0;
        do {
            const uint32_t h = family_name();
            for (const face* f = d.m_faces; f != nullptr && s.family == 0; f = f->next) {
                if (f->family == h) s.family = h;
            }
        } while (take_if(','));
    }
    // the shorthand: style and weight, size, families
    bool a_font(origin o) {
        style& s = top();
        static const property sets[] = {p_font_size, p_family, p_weight, p_slant};
        for (property w : sets) {
            if (o < e.from[w]) return true;
        }
        for (property w : sets) e.from[w] = o;
        s.weight = 400;
        s.italic = false;
        for (;;) {
            space();
            const int c = now();
            if (is_letter(c)) {
                const uint32_t w = name(true);
                if (w == hash_of("inherit")) return true;
                (void)a_keyword(p_slant, w);
                if (w != hash_of("normal")) (void)a_keyword(p_weight, w);
                continue;
            }
            length l;
            if (!a_length(&l)) return false;
            space();
            if (l.in == unit::user && is_digit(now()) && l.value >= 100 * k_one) {
                s.weight = uint16_t(math::clamp<number>(l.value >> 20, 1, 1000));
                continue;
            }
            s.font_size = to_16(l.in == unit::percent ? times(l.value, from_16(s.font_size)) / 100 : resolve(l, axis::both));
            if (take_if('/')) {
                if (!a_length(&l)) return false;
            }
            a_family(s);
            return true;
        }
    }
    // name: value; until the end or a brace. As CSS asks, a bad one is left out and the rest read on
    void declarations(origin o) {
        for (;;) {
            space();
            if (now() < 0 || now() == '}') return;
            const uint32_t h = name(true);
            space();
            if (h != 0 && take_if(':')) (void)a_property(h, o);
            skip_value();
            (void)take_if(';');
        }
    }

    // ---- attributes ----

    bool a_transform(xform* out_xform) {
        xform all;
        for (comma(); now() >= 0; comma()) {
            const uint32_t h = name(true);
            space();
            if (h == hash_of("none") && now() < 0) break;
            const bool known = h == hash_of("matrix") || h == hash_of("translate") || h == hash_of("scale") || h == hash_of("rotate") || h == hash_of("skewx") || h == hash_of("skewy");
            if (!known || !take_if('(')) return false;
            number v[6];
            int n = 0;
            for (space(); now() != ')'; comma()) {
                if (n == 6 || !plain(&v[n++])) return false;
            }
            xform m;
            const number one = k_one;
            switch (h) {
                case hash_of("matrix"):
                    if (n != 6) return false;
                    m = xform(v[0], v[1], v[2], v[3], v[4], v[5]);
                    break;
                case hash_of("translate"):
                    if (n != 1 && n != 2) return false;
                    m = xform(one, 0, 0, one, v[0], n == 2 ? v[1] : 0);
                    break;
                case hash_of("scale"):
                    if (n != 1 && n != 2) return false;
                    m = xform(v[0], 0, 0, v[n - 1], 0, 0);
                    break;
                case hash_of("rotate"): {
                    if (n != 1 && n != 3) return false;
                    const angle a(fixed16_16::from_raw(to_16(v[0])));
                    const number c = trig(math::cos_angle(a)), s = trig(math::sin_angle(a));
                    m = xform(c, s, -s, c, 0, 0);
                    if (n == 3) m = xform(one, 0, 0, one, -v[1], -v[2]).then(m).then(xform(one, 0, 0, one, v[1], v[2]));
                    break;
                }
                case hash_of("skewx"):
                case hash_of("skewy"): {
                    if (n != 1) return false;
                    const angle a(fixed16_16::from_raw(to_16(v[0])));
                    const int32_t s = math::sin_angle(a), c = math::cos_angle(a);
                    const number t = c == 0 ? (s < 0 ? -k_most : k_most) : number(s) * k_one / c;
                    m = h == hash_of("skewx") ? xform(one, 0, t, one, 0, 0) : xform(one, t, 0, one, 0, 0);
                    break;
                }
                default: return false;
            }
            ++p;  // (its parenthesis)
            all = m.then(all);
        }
        *out_xform = all;
        return true;
    }
    static number trig(int32_t q15) { return (number(q15) * k_one + (q15 < 0 ? -16383 : 16383)) / 32767; }
    bool a_view_box() {
        for (number& v : e.box) {
            comma();
            if (!plain(&v)) return false;
        }
        e.has_box = e.box[2] > 0 && e.box[3] > 0;
        return e.box[2] >= 0 && e.box[3] >= 0;
    }
    bool an_aspect() {
        for (;;) {
            const uint32_t w = keyword();
            if (w == 0) return now() < 0;
            e.slice = w == hash_of("slice") ? true : w == hash_of("meet") ? false : e.slice;
            if (w == hash_of("none")) e.stretch = true;
            static const uint32_t aligns[] = {hash_of("xminymin"), hash_of("xmidymin"), hash_of("xmaxymin"), hash_of("xminymid"), hash_of("xmidymid"),
                                              hash_of("xmaxymid"), hash_of("xminymax"), hash_of("xmidymax"), hash_of("xmaxymax")};
            for (uint8_t i = 0; i < 9; ++i) {
                if (w == aligns[i]) {
                    e.align_x = i % 3;
                    e.align_y = i / 3;
                }
            }
        }
    }
    // a length's slot in this element; s_count for something else
    static slot slot_of(uint32_t h) {
        switch (h) {
            case hash_of("x"): return s_x;
            case hash_of("y"): return s_y;
            case hash_of("width"): return s_width;
            case hash_of("height"): return s_height;
            case hash_of("rx"): return s_rx;
            case hash_of("ry"): return s_ry;
            case hash_of("r"): return s_r;
            case hash_of("cx"): return s_cx;
            case hash_of("cy"): return s_cy;
            case hash_of("x1"): return s_x1;
            case hash_of("y1"): return s_y1;
            case hash_of("x2"): return s_x2;
            case hash_of("y2"): return s_y2;
            case hash_of("fx"): return s_fx;
            case hash_of("fy"): return s_fy;
            case hash_of("fr"): return s_fr;
            case hash_of("dx"): return s_dx;
            case hash_of("dy"): return s_dy;
            case hash_of("offset"): return s_offset;
            default: return s_count;
        }
    }
    bool is_text() const { return e.tag == hash_of("text") || e.tag == hash_of("tspan"); }
    // One attribute's value. False if it can't be read
    bool an_attribute(uint32_t h) {
        const slot at = slot_of(h);
        if (at != s_count) {
            space();
            if (now() < 0) return true;  // (empty)
            if (is_letter(now())) return name(true) == hash_of("auto");
            if (!a_length(&e.at[at])) return false;
            e.has |= uint32_t(1) << at;
            space();
            return now() < 0 || is_text();
        }
        switch (h) {
            case hash_of("d"):
                if (e.tag != hash_of("path")) return true;
                begin_shape();
                return path_data();
            case hash_of("points"):
                if (e.tag != hash_of("polyline") && e.tag != hash_of("polygon")) return true;
                begin_shape();
                return points();
            case hash_of("id"): e.id = whole_name(); return true;
            case hash_of("class"):
                for (space(); now() >= 0; space()) {
                    const uint32_t n = whole_name();
                    if (e.name_count < sizeof(e.names) / sizeof(e.names[0])) e.names[e.name_count++] = n;
                }
                return true;
            case hash_of("style"): declarations(origin::element); return true;
            case hash_of("transform"): return a_transform(&e.own);
            case hash_of("gradientTransform"): e.set |= g_transform; return a_transform(&e.own);
            case hash_of("clipPathUnits"): e.set |= g_clip_units; e.user_units = keyword() != hash_of("objectboundingbox"); return true;
            case hash_of("gradientUnits"): {
                const uint32_t w = keyword();
                e.set |= g_units;
                e.user_units = w == hash_of("userspaceonuse");
                return e.user_units || w == hash_of("objectboundingbox");
            }
            case hash_of("spreadMethod"): {
                const uint32_t w = keyword();
                e.set |= g_spread;
                e.spread = w == hash_of("reflect") ? spread_method::reflect : w == hash_of("repeat") ? spread_method::repeat : spread_method::pad;
                return w == hash_of("pad") || e.spread != spread_method::pad;
            }
            case hash_of("href"):
            case hash_of("xlink:href"):
                space();
                if (take_if('#')) {
                    e.link = whole_name();
                } else if (e.tag == hash_of("image")) {
                    return a_photo() || status == gfx_result::success;
                }
                return true;
            case hash_of("viewBox"): return a_view_box();
            case hash_of("preserveAspectRatio"): return an_aspect();
            case hash_of("xml:space"): {
                const uint32_t w = keyword();
                if (w == hash_of("preserve")) top().preserve = true;
                if (w == hash_of("default")) top().preserve = false;
                return true;
            }
            default: return a_property(h, origin::attribute);
        }
    }
    // up to a space or the end
    uint32_t whole_name() {
        uint32_t h = k_hash;
        for (int c; (c = now()) >= 0 && !is_space(c); ++p) h = hash_add(h, uint8_t(c));
        return h;
    }
    // Starts an element inside the one it's in, reads its attributes, and works out its
    // style. The markup is left on what follows them.
    bool open(uint32_t tag) {
        if (styles.count >= 256) return wrong(gfx_result::not_supported);
        style s = styles.count == 0 ? style() : top();
        s.tag = tag;
        // (what isn't inherited)
        s.stop = rgba(0, 0, 0, 255);
        s.stop_opacity = 255;
        if (!styles.add(alloc, s)) return fail(gfx_result::out_of_memory);
        e = element(tag);
        if (!next()) return false;
        while (node() == ml_node_type::attribute) {
            const uint32_t h = hash_of(markup().value());
            if (!next()) return false;
            if (node() == ml_node_type::attribute_content) {
                source = from::attribute;
                p = markup().value();
                if (!an_attribute(h)) {
                    // (running out of memory isn't the file's fault)
                    if (!d.m_lenient || status != gfx_result::success) return wrong();
                    note();
                }
                while (node() == ml_node_type::attribute_content && next()) {
                }
                source = from::nowhere;
                p = "";
                if (status != gfx_result::success) return false;
            }
            if (node() == ml_node_type::attribute_end && !next()) return false;
        }
        for (const rule* r = rules; r != nullptr; r = r->next) apply(*r);
        style& t = top();
        t.opacity = uint8_t(helpers::div255(uint32_t(t.opacity) * e.opacity));
        t.place = e.own.then(t.place);
        if (e.clip != 0) {
            const clip_path* c = clips;
            while (c != nullptr && c->id != e.clip) c = c->next;
            if (c != nullptr) {
                t.clip = c;
                t.clip_place = t.place;
            }
        }
        return true;
    }
    void close() { --styles.count; }
    void apply(const rule& r) {
        if ((r.tag != 0 && r.tag != e.tag) || (r.id != 0 && r.id != e.id)) return;
        bool named = r.name == 0;
        for (uint8_t i = 0; i < e.name_count; ++i) named = named || e.names[i] == r.name;
        if (!named) return;
        source = from::memory;
        p = r.text;
        p_end = p + r.size;
        declarations(r.id != 0 ? origin::id : r.name != 0 ? origin::name : origin::tag);
        source = from::nowhere;
        p = "";
    }

    // ---- shapes ----

    // How finely to keep a shape: the picture's longer side comes to 512 to 1024 units (finer than that is only more lines)
    int fineness_of(const xform& m) const {
        const uint32_t s = m.biggest();
        if (s == 0) return 0;
        const uint64_t reach = (uint64_t(side) << 32) / s;  // in its units, 12 fraction bits
        int n = 0;
        while (n < 11 && (reach << (n + 1)) <= (uint64_t(1024) << 12)) ++n;
        while (n <= 0 && n > -8 && (reach >> -n) > (uint64_t(1024) << 12)) --n;
        return n;
    }
    void begin_shape() {
        if (e.shaped) return;
        e.shaped = true;
        // (a clip's shapes go together, in one)
        if (clipping != nullptr && clipping->any) return;
        shape.clear();
        fineness = fineness_of(source == from::nowhere ? top().place : e.own.then(top().place));
    }
    int32_t raw(number v) const {
        const int down = 12 - fineness;
        const number r = (v + (number(1) << (down - 1))) >> down;
        constexpr int32_t most = helpers::geometry_limit;
        return r > most ? most : r < -most ? -most : int32_t(r);
    }
    fixed24_8 to(number v) const { return fixed24_8::from_raw(raw(v)); }
    // a flag in an arc: they can be run together
    bool flag(bool* out_value) {
        comma();
        const int c = take();
        *out_value = c == '1';
        return c == '0' || c == '1';
    }
    bool path_data() {
        number x = 0, y = 0, sx = 0, sy = 0;
        int command = 0;
        for (space(); now() >= 0; space()) {
            const int c = now();
            if (is_letter(c)) {
                if (command == 0 && to_lower(c) != 'm') return c == 'n' && name(true) == hash_of("none");  // (another way to say nothing)
                command = c;
                if (to_lower(c) != 'z' && !strchr("mlhvcsqta", to_lower(c))) return false;
                ++p;
            } else if (command == 0 || to_lower(command) == 'z') {
                return false;
            } else {
                comma();
            }
            const bool relative = command >= 'a';
            const int what = to_lower(command);
            if (what == 'z') {
                if (!keep(shape.close())) return false;
                x = sx;
                y = sy;
                continue;
            }
            number v[7];
            bool big = false, sweep = false;
            const int count = what == 'c' ? 6 : what == 's' || what == 'q' ? 4 : what == 'h' || what == 'v' ? 1 : what == 'a' ? 5 : 2;
            for (int i = 0; i < count; ++i) {
                if (what == 'a' && i == 3 && (!flag(&big) || !flag(&sweep))) return false;
                if (i != 0) comma();
                if (!plain(&v[i])) return false;
                if (!relative || (what == 'a' && i < 3)) continue;
                v[i] = limit(v[i] + (what == 'v' || (what != 'h' && ((i ^ (what == 'a' ? 1 : 0)) & 1) != 0) ? y : x));
            }
            gfx_result r;
            switch (what) {
                case 'm':
                    r = shape.move_to(to(v[0]), to(v[1]));
                    sx = v[0];
                    sy = v[1];
                    command = relative ? 'l' : 'L';
                    break;
                case 'l': r = shape.line_to(to(v[0]), to(v[1])); break;
                case 'h': r = shape.line_to(to(v[0]), to(y)); break;
                case 'v': r = shape.line_to(to(x), to(v[0])); break;
                case 'c': r = shape.cubic_to(to(v[0]), to(v[1]), to(v[2]), to(v[3]), to(v[4]), to(v[5])); break;
                case 's': r = shape.smooth_cubic_to(to(v[0]), to(v[1]), to(v[2]), to(v[3])); break;
                case 'q': r = shape.quad_to(to(v[0]), to(v[1]), to(v[2]), to(v[3])); break;
                case 't': r = shape.smooth_quad_to(to(v[0]), to(v[1])); break;
                default: r = shape.arc_to(to(v[0]), to(v[1]), fixed24_8::from_raw(limit32(v[2] % (360 * k_one)) >> 12), big, sweep, to(v[3]), to(v[4])); break;
            }
            if (!keep(r)) return false;
            if (what == 'h') {
                x = v[0];
            } else if (what == 'v') {
                y = v[0];
            } else {
                x = v[count - 2];
                y = v[count - 1];
            }
        }
        return status == gfx_result::success;
    }
    bool points() {
        bool first = true;
        for (space(); now() >= 0; comma()) {
            number x, y;
            if (!plain(&x)) return false;
            comma();
            if (!plain(&y) || !keep(first ? shape.move_to(to(x), to(y)) : shape.line_to(to(x), to(y)))) return false;
            first = false;
        }
        return status == gfx_result::success;
    }
    number at(slot s, axis which, number otherwise = 0) { return e.given(s) ? resolve(e.at[s], which) : otherwise; }
    // a shape's element, drawn or added to a clip
    bool a_shape(uint32_t tag) {
        if (!open(tag)) return false;
        begin_shape();
        gfx_result r = gfx_result::success;
        const number x = at(s_x, axis::x), y = at(s_y, axis::y), cx = at(s_cx, axis::x), cy = at(s_cy, axis::y);
        number rx = at(s_rx, axis::x), ry = at(s_ry, axis::y);
        if (!e.given(s_rx)) rx = ry;
        if (!e.given(s_ry)) ry = rx;
        switch (tag) {
            case hash_of("rect"): {
                // (from its edges, so one that meets another has the same one)
                const number w = at(s_width, axis::x), h = at(s_height, axis::y);
                const fixed24_8 left = to(x), up = to(y);
                r = shape.rectangle(left, up, to(x + w) - left, to(y + h) - up, to(rx), to(ry));
                break;
            }
            case hash_of("circle"): r = shape.circle(to(cx), to(cy), to(at(s_r, axis::both))); break;
            case hash_of("ellipse"): r = shape.ellipse(to(cx), to(cy), to(rx), to(ry)); break;
            case hash_of("line"): r = shape.line(to(at(s_x1, axis::x)), to(at(s_y1, axis::y)), to(at(s_x2, axis::x)), to(at(s_y2, axis::y))); break;
            case hash_of("polygon"): r = shape.close(); break;
            default: break;
        }
        if (!keep(r)) return false;
        if (clipping == nullptr) {
            if (!draw(top(), nullptr)) return false;
        } else if (!clipping->any) {
            clipping->any = true;
            clipping->own = e.own.then(clipping->own);
            clipping->fineness = fineness;
            clipping->rule = top().clip_rule;
        }
        close();
        return skip_rest() && next();
    }
    // tells the sink where shapes go
    void place(const xform& m, int fine) {
        if (any_placed && placed == m && placed_fineness == fine) return;
        any_placed = true;
        placed = m;
        placed_fineness = fine;
        // with as many of its bits as leave a big draw room
        int more = fine + 4;
        const uint32_t s = m.biggest();
        while (more > 0 && shifted(number(s), more - 4 - fine) >= (number(1) << 23)) --more;
        if (more < 0) more = 0;
        auto term = [&](int32_t v) {
            const int up = more - 4 - fine;
            return limit32(up >= 0 ? shifted(v, up) : (shifted(v, up + 1) + 1) >> 1);
        };
        sink->transform(matrix::from_raw(term(m.a), term(m.b), term(m.c), term(m.d), limit32(int64_t(m.e) * 16), limit32(int64_t(m.f) * 16)), unsigned(more));
    }
    // and what cuts them off
    bool cut(const style& s) {
        if (clipped == s.clip && (clipped == nullptr || clipped_place == s.clip_place)) return true;
        clipped = s.clip;
        clipped_place = s.clip_place;
        if (clipped == nullptr) return keep(sink->clip(nullptr, fill_rule::non_zero));
        place(clipped->own.then(clipped_place), clipped->fineness);
        return keep(sink->clip(&clipped->shape, clipped->rule));
    }
    static uint8_t alpha_of(const style& s, uint8_t own) { return uint8_t(helpers::div255(uint32_t(s.opacity) * own)); }
    // fills and strokes the shape. box: what a gradient on its bounds goes by, if not those
    bool draw(const style& s, const extent* box) {
        if (sink == nullptr || s.none || s.invisible || s.opacity == 0 || shape.empty() || s.place.biggest() == 0) return true;
        if (!cut(s)) return false;
        place(s.place, fineness);
        if (s.fill.kind != paint_kind::none && s.fill_opacity != 0) {
            const vector_paint* const v = paint_of(s.fill, s, alpha_of(s, s.fill_opacity), box);
            if (v != nullptr && !keep(sink->fill(shape, *v, s.rule))) return false;
        }
        if (s.line.kind != paint_kind::none && s.line_opacity != 0 && s.width > 0) {
            const vector_paint* const v = paint_of(s.line, s, alpha_of(s, s.line_opacity), box);
            if (v == nullptr) return true;
            // (0 would be a hairline)
            const int32_t w = raw(from_16(s.width));
            stroke_style how(fixed24_8::from_raw(w == 0 ? 1 : w), s.cap, s.join, fixed24_8::from_raw(s.miter < 65536 ? 256 : s.miter >> 8));
            if (s.dash_count != 0) {
                for (uint8_t i = 0; i < s.dash_count; ++i) dash[i] = to(from_16(s.dashes[i]));
                how.dashed_in_place(dash, s.dash_count, to(from_16(s.dash_offset)));
            }
            if (!keep(sink->stroke(shape, *v, how))) return false;
        }
        return true;
    }

    // ---- paints ----

    // (one at a time)
    union paint_room {
        vector_paint paint;
        paint_room() {}
        ~paint_room() {}
    } room;
    template <typename T>
    const vector_paint* use(const T& value) {
        return new (helpers::place{&room.paint}) vector_paint(value);
    }
    // null for nothing to draw
    const vector_paint* paint_of(const paint_value& v, const style& s, uint8_t alpha, const extent* box) {
        paint_kind kind = v.kind;
        if (kind == paint_kind::server) {
            const gradient* const g = find(v.server);
            bool there = false;
            const vector_paint* const r = g == nullptr ? nullptr : gradient_paint(*g, s, alpha, box, &there);
            if (there) return r;
            kind = v.otherwise;
        }
        if (kind == paint_kind::none) return nullptr;
        const rgba c = kind == paint_kind::current ? s.current : v.flat;
        return use(c.opacity8(uint8_t(helpers::div255(uint32_t(c.opacity8()) * alpha))));
    }
    const gradient* find(uint32_t id) const {
        const gradient* g = id == 0 ? nullptr : gradients;
        while (g != nullptr && g->id != id) g = g->next;
        return g;
    }
    static fixed16_16 coordinate(int64_t v) { return fixed16_16::from_raw(limit32(v)); }
    // out_there false: it can't be used, so the color after it is
    const vector_paint* gradient_paint(const gradient& first, const style& s, uint8_t alpha, const extent* box, bool* out_there) {
        // what it doesn't say, the one it refers to does
        uint8_t set = 0;
        uint32_t has = 0;
        bool user_units = false;
        spread_method spread = spread_method::pad;
        xform own;
        const bool round = first.radial;
        length at[6] = {{0, unit::user}, {0, unit::user}, {100 * k_one, unit::percent}, {0, unit::user}, {0, unit::user}, {0, unit::user}};
        if (round) at[0] = at[1] = at[2] = length{50 * k_one, unit::percent};
        const gradient_stop<rgba>* colors = nullptr;
        uint32_t count = 0;
        const gradient* g = &first;
        for (int i = 0; g != nullptr && i < 16; ++i, g = find(g->link)) {
            const uint8_t adds = uint8_t(g->set & ~set);
            if ((adds & g_units) != 0) user_units = g->user_units;
            if ((adds & g_spread) != 0) spread = g->spread;
            if ((adds & g_transform) != 0) own = g->own;
            set |= g->set;
            for (int j = 0; g->radial == round && j < 6; ++j) {
                if ((g->has & ~has) >> j & 1u) at[j] = g->at[j];
            }
            if (g->radial == round) has |= g->has;
            if (count == 0) {
                colors = g->stops;
                count = g->stop_count;
            }
        }
        *out_there = true;
        if (count == 0) return nullptr;
        // gradient space to the shape's: 20 fraction bits, and 16 in x and y
        int64_t a = own.a, b = own.b, c = own.c, f = own.d, x = own.e, y = own.f;
        extent own_box{0, 0, 0, 0, false};
        if (user_units) {
            a = shifted(a, fineness);
            b = shifted(b, fineness);
            c = shifted(c, fineness);
            f = shifted(f, fineness);
            x = shifted(x, fineness + 4);
            y = shifted(y, fineness + 4);
        } else {
            if (box == nullptr) {
                shape.edges(own_box);
                box = &own_box;
            }
            const int64_t w = int64_t(box->x2) - box->x1, h = int64_t(box->y2) - box->y1;
            // (no box: as if it weren't there)
            if (!box->any || w <= 0 || h <= 0) {
                *out_there = false;
                return nullptr;
            }
            a = a * w >> 8;
            b = b * h >> 8;
            c = c * w >> 8;
            f = f * h >> 8;
            x = (x * w >> 4) + int64_t(box->x1) * 256;
            y = (y * h >> 4) + int64_t(box->y1) * 256;
        }
        number v[6];
        for (int i = 0; i < 6; ++i) {
            const axis which = round && (i == 2 || i == 5) ? axis::both : (round && i > 2 ? i - 3 : i) % 2 == 0 ? axis::x : axis::y;
            v[i] = user_units ? resolve(at[i], which) : at[i].in == unit::percent ? at[i].value / 100 : at[i].value;
        }
        if (round) {
            if ((has & 8u) == 0) v[3] = v[0];
            if ((has & 16u) == 0) v[4] = v[1];
        }
        const rgba last = colors[count - 1].color;
        if (count == 1 || (round ? v[2] <= 0 : v[0] == v[2] && v[1] == v[3])) return use(last.opacity8(uint8_t(helpers::div255(uint32_t(last.opacity8()) * alpha))));
        const bool turns = b != 0 || c != 0;
        matrix m;
        if (round ? !turns && a == f && a > 0 : (!turns && (v[0] == v[2] || v[1] == v[3])) || (a == f && b == -c)) {
            // the same gradient, in the shape's own coordinates
            for (int i = 0; i < (round ? 5 : 4); i += round ? 3 : 2) {
                const number px = v[i], py = v[i + 1];
                v[i] = ((times(px, limit(a)) + times(py, limit(c))) >> 4) + x;
                v[i + 1] = ((times(px, limit(b)) + times(py, limit(f))) >> 4) + y;
            }
            if (round) {
                v[2] = times(v[2], limit(a)) >> 4;
                v[5] = times(v[5], limit(a)) >> 4;
            }
        } else {
            // scaled so its units are about the picture's: as fine as they can be
            // without the matrix, inverted, losing what it needs
            int64_t most = 0;
            const int64_t terms[] = {a, b, c, f};
            for (int64_t t : terms) most = (t < 0 ? -t : t) > most ? (t < 0 ? -t : t) : most;
            const int64_t want = shifted(int64_t(1) << 40, fineness) / s.place.biggest();
            int n = 0;
            while (n < 24 && (most >> n) > want) ++n;
            while (n <= 0 && n > -24 && (most << -n) <= want / 2) --n;
            for (number& t : v) t = shifted(t, n - 4);
            auto term = [&](int64_t t) { return limit32(shifted(t, -n - 4)); };
            m = matrix::from_raw(term(a), term(b), term(c), term(f), limit32(x), limit32(y));
        }
        if (round) {
            radial = radial_gradient<rgba>({coordinate(v[0]), coordinate(v[1])}, coordinate(v[2]), {coordinate(v[3]), coordinate(v[4])}, coordinate(v[5]), colors, count, spread);
            radial.transform = m;
            radial.opacity = alpha;
            return use(radial);
        }
        linear = linear_gradient<rgba>({coordinate(v[0]), coordinate(v[1]), coordinate(v[2]), coordinate(v[3])}, colors, count, spread);
        linear.transform = m;
        linear.opacity = alpha;
        return use(linear);
    }
    bool a_gradient(uint32_t tag) {
        if (!open(tag)) return false;
        gradient* const g = static_cast<gradient*>(remember(sizeof(gradient)));
        if (g == nullptr) return false;
        const bool round = tag == hash_of("radialGradient");
        new (helpers::place{g}) gradient{gradients, e.id, e.link, round, e.user_units, e.set, e.spread, e.own, 0, {}, nullptr, 0};
        static const slot line[6] = {s_x1, s_y1, s_x2, s_y2, s_count, s_count}, circles[6] = {s_cx, s_cy, s_r, s_fx, s_fy, s_fr};
        for (int i = 0; i < 6; ++i) {
            const slot at = round ? circles[i] : line[i];
            if (at == s_count || !e.given(at)) continue;
            g->at[i] = e.at[at];
            // (relative to this element's font, not the one it paints)
            if (g->at[i].in == unit::em || g->at[i].in == unit::ex) g->at[i] = length{resolve(e.at[at], axis::both), unit::user};
            g->has |= 1u << i;
        }
        gradients = g;
        stops.count = 0;
        while (node() != ml_node_type::element_end) {
            if (node() != ml_node_type::element) {
                if (!next()) return false;
                continue;
            }
            if (hash_tag(markup().value()) != hash_of("stop")) {
                if (!skip_element()) return false;
                continue;
            }
            if (!open(hash_of("stop"))) return false;
            const style& s = top();
            number at = e.given(s_offset) ? e.at[s_offset].value : 0;
            if (e.at[s_offset].in == unit::percent) at /= 100;
            const rgba c = s.stop.opacity8(uint8_t(helpers::div255(uint32_t(s.stop.opacity8()) * s.stop_opacity)));
            if (!stops.add(alloc, gradient_stop<rgba>(ufixed16_16::from_raw(uint32_t(math::clamp<number>(at, 0, k_one) >> 4)), c))) return fail(gfx_result::out_of_memory);
            close();
            if (!skip_rest() || !next()) return false;
        }
        if (stops.count != 0) {
            void* const m = remember(sizeof(gradient_stop<rgba>) * stops.count);
            if (m == nullptr) return false;
            memcpy(m, static_cast<const void*>(stops.items), sizeof(gradient_stop<rgba>) * stops.count);
            g->stops = static_cast<gradient_stop<rgba>*>(m);
            g->stop_count = stops.count;
        }
        close();
        return next();
    }

    // ---- style sheets ----

    // to the end of a block, or of a statement that has none
    void skip_block() {
        int depth = 0, quote = 0;
        for (int c; (c = take()) >= 0;) {
            if (quote != 0) {
                if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || c == '\'') quote = c;
            if (c == '{') ++depth;
            if ((c == ';' && depth == 0) || (c == '}' && --depth <= 0)) return;
        }
    }
    bool a_sheet() {
        if (!open(hash_of("style"))) return false;
        close();
        if (node() == ml_node_type::content || (node() != ml_node_type::element && node() != ml_node_type::element_end)) {
            source = from::content;
            p = node() == ml_node_type::content ? markup().value() : "";
            for (space(); now() >= 0 && status == gfx_result::success; space()) {
                if (take_if('@')) {
                    if (name(true) == hash_of("font-face")) {
                        if (!a_face()) return false;
                    } else {
                        skip_block();
                    }
                } else if (!a_rule()) {
                    return false;
                }
            }
            source = from::nowhere;
        }
        return status == gfx_result::success && skip_rest() && next();
    }
    bool a_rule() {
        rule* const before = last_rule;
        bool known = true;  // this selector
        uint32_t tag = 0, called = 0, id = 0;
        bool any = false;
        for (;;) {
            space();
            const int c = now();
            if (c < 0) return true;
            if (c == ',' || c == '{') {
                if (known && any) {
                    rule* const r = static_cast<rule*>(remember(sizeof(rule)));
                    if (r == nullptr) return false;
                    new (helpers::place{r}) rule{nullptr, tag, called, id, nullptr, 0};
                    (last_rule != nullptr ? last_rule->next : rules) = r;
                    last_rule = r;
                }
                known = true;
                any = false;
                tag = called = id = 0;
                ++p;
                if (c == '{') break;
                continue;
            }
            // one with no spaces in it
            if (any) known = false;
            any = true;
            if (c == '*') {
                ++p;
            } else if (is_name(c)) {
                tag = name(false);
            }
            while (now() == '.' || now() == '#') {
                uint32_t& part = take() == '.' ? called : id;
                if (part != 0) known = false;
                part = name(false);
            }
            const int after = now();
            if (after >= 0 && !is_space(after) && after != ',' && after != '{') {
                known = false;
                ++p;
            }
        }
        // what it says, kept as it is
        chars.count = 0;
        int quote = 0;
        for (int c; (c = take()) >= 0 && (quote != 0 || c != '}');) {
            if (quote == 0 && (c == '"' || c == '\'')) quote = c; else if (c == quote) quote = 0;
            if (last_rule != before && !chars.add(alloc, char(c))) return fail(gfx_result::out_of_memory);
        }
        if (last_rule == before) return status == gfx_result::success;
        char* const text = static_cast<char*>(remember(chars.count + 1u));
        if (text == nullptr) return false;
        if (chars.count != 0) memcpy(text, chars.items, chars.count);
        for (rule* r = before != nullptr ? before->next : rules; r != nullptr; r = r->next) {
            r->text = text;
            r->size = chars.count;
        }
        return status == gfx_result::success;
    }
    bool a_face() {
        if (d.m_whole || (d.m_fonts == nullptr && d.m_raster_fonts == nullptr)) {
            // it's here, or it couldn't be read, or it isn't wanted
            skip_block();
            return status == gfx_result::success;
        }
        space();
        if (!take_if('{')) return wrong();
        allocator& a = *d.m_embed_alloc;
        void* const m = a.allocate(a.state, sizeof(face), alignof(face));
        if (m == nullptr) return fail(gfx_result::out_of_memory);
        fresh = new (helpers::place{m}) face(a);
        for (;;) {
            space();
            if (now() < 0 || now() == '}') break;
            const uint32_t h = name(true);
            space();
            if (take_if(':')) {
                space();
                if (h == hash_of("font-family")) fresh->family = family_name();
                if (h == hash_of("font-weight")) {
                    number v;
                    if (is_letter(now())) {
                        fresh->weight = name(true) == hash_of("bold") ? 700 : 400;
                    } else if (plain(&v)) {
                        fresh->weight = uint16_t(math::clamp<number>(v >> 20, 1, 1000));
                    }
                }
                if (h == hash_of("font-style")) {
                    const uint32_t w = name(true);
                    fresh->italic = w == hash_of("italic") || w == hash_of("oblique");
                }
                if (h == hash_of("src") && fresh->kind == nullptr && !face_source()) return false;
            }
            skip_value();
            (void)take_if(';');
        }
        (void)take();
        face* const f = fresh;
        fresh = nullptr;
        if (f->kind == nullptr) {
            face::destroy(f);
            return status == gfx_result::success;
        }
        face** last = &d.m_faces;
        while (*last != nullptr) last = &(*last)->next;
        *last = f;
        return status == gfx_result::success;
    }
    // the first of a font's sources that's in the file and can be read. False only for
    // what stops the draw
    bool face_source() {
        for (;;) {
            space();
            if (name(true) != hash_of("url") || !take_if('(')) {
                // (local(), and the format() and tech() that follow a url)
                if (now() == '(') {
                    while (now() >= 0 && !take_if(')')) ++p;
                    continue;
                }
                if (take_if(',')) continue;
                return status == gfx_result::success;
            }
            space();
            const int quote = now() == '"' || now() == '\'' ? take() : 0;
            const uint32_t scheme = name(true);
            bool loaded = false;
            if (scheme == hash_of("data") && take_if(':')) {
                // whatever type it says it is, the font's own first bytes say better
                uint32_t part = k_hash;
                for (int c; (c = now()) >= 0 && c != ',' && c != ')'; ++p) part = c == ';' ? k_hash : hash_add(part, uint8_t(to_lower(c)));
                if (take_if(',') && part == hash_of("base64")) {
                    if (!unpack(*fresh)) return false;
                    loaded = load();
                    if (status != gfx_result::success) return false;
                }
            }
            for (int c; (c = now()) >= 0 && c != (quote != 0 ? quote : ')'); ++p) {
            }
            if (quote != 0) (void)take();
            space();
            (void)take_if(')');
            if (loaded) return true;
        }
    }
    // base64 into memory
    bool unpack(embedded& f) {
        f.size = 0;
        f.where = tape::jump{0, 0};
        uint32_t bits = 0, held = 0, before = 0;
        const char* chunk = nullptr;
        for (;;) {
            const bool turn = (source == from::content || source == from::attribute) && *p == 0;
            // where the markup had read to, as a piece of nothing but base64 ends
            const uint32_t ended = turn ? now_reading->in.position() : 0;
            const int c = now();
            if (c < 0) return status == gfx_result::success;
            const int v = base64_value(c);
            if (turn && chunk != nullptr && v >= 0) {
                // (kept one behind: the last piece isn't only that)
                if (f.where.from == 0) f.where.from = f.where.to = ended;
                if (before != 0) f.where.to = before;
                before = ended;
            }
            chunk = p;
            if (v < 0) {
                if (is_space(c)) {
                    ++p;
                    continue;
                }
                break;
            }
            ++p;
            bits = bits << 6 | uint32_t(v);
            held += 6;
            if (held < 8) continue;
            held -= 8;
            if (f.size == f.room && !f.resize(f.room == 0 ? 4096 : f.room * 2)) return fail(gfx_result::out_of_memory);
            f.data[f.size++] = uint8_t(bits >> held);
        }
        return true;
    }
    // whether what's been unpacked is a font it can draw from
    bool load() {
        face& f = *fresh;
        f.in.set(f.data, f.size);
        gfx_result r = gfx_result::success;
        const helpers::svg_fonts* const kinds[] = {d.m_fonts, d.m_raster_fonts};
        for (const helpers::svg_fonts* k : kinds) {
            if (k == nullptr || f.size == 0 || !k->open(f.in, *f.alloc, &f.font, &r)) {
                if (r == gfx_result::out_of_memory) return fail(r);
                continue;
            }
            f.kind = k;
            f.trim();
            return true;
        }
        return false;
    }

    // ---- images ----

    // An image's href that isn't in this file by its id. False if it can't be had
    bool a_photo() {
        if (d.m_images == nullptr) return false;
        const uint32_t at = now_reading->in.position();
        for (const photo* f = d.m_photos; f != nullptr; f = f->next) {
            if (f->at == at) {
                e.image = f->picture;
                return true;
            }
        }
        if (name(true) != hash_of("data") || !take_if(':')) return false;
        uint32_t part = k_hash;
        for (int c; (c = now()) >= 0 && c != ','; ++p) part = c == ';' ? k_hash : hash_add(part, uint8_t(to_lower(c)));
        if (!take_if(',') || part != hash_of("base64")) return false;
        allocator& a = *d.m_embed_alloc;
        void* const m = a.allocate(a.state, sizeof(photo), alignof(photo));
        if (m == nullptr) return fail(gfx_result::out_of_memory);
        photo* const f = fresh_photo = new (helpers::place{m}) photo(a, d.m_images, at);
        if (!unpack(*f)) return false;
        f->in.set(f->data, f->size);
        gfx_result r = gfx_result::success;
        f->picture = f->size == 0 ? nullptr : f->kind->open(f->in, a, alloc, &r);
        if (r == gfx_result::out_of_memory) return fail(r);
        if (f->picture != nullptr) f->trim(); else f->release();
        fresh_photo = nullptr;
        f->next = d.m_photos;
        d.m_photos = f;
        e.image = f->picture;
        return true;
    }
    bool an_image() {
        if (!open(hash_of("image"))) return false;
        const style& s = top();
        if (e.image != nullptr && sink != nullptr && !s.none && !s.invisible && s.opacity != 0) {
            const size16 own = e.image->dimensions();
            const number iw = number(own.width) * k_one, ih = number(own.height) * k_one;
            number w = at(s_width, axis::x), h = at(s_height, axis::y);
            if (!e.given(s_width)) w = e.given(s_height) ? over(times(h, iw), ih) : iw;
            if (!e.given(s_height)) h = over(times(w, ih), iw);
            if (w > 0 && h > 0 && iw > 0 && ih > 0) {
                number sx = over(w, iw), sy = over(h, ih), x = 0, y = 0;
                if (!e.stretch) {
                    sx = sy = e.slice == (sx > sy) ? sx : sy;
                    x = (w - times(iw, sx)) * e.align_x / 2;
                    y = (h - times(ih, sy)) * e.align_y / 2;
                }
                // sliced, what's outside its box doesn't show
                auto corner = [](number at, number scale, number most) { return fixed24_8::from_raw(int32_t(math::clamp<number>(over(at, scale), 0, most) >> 12)); };
                const coord_point from(corner(-x, sx, iw), corner(-y, sy, ih)), to(corner(w - x, sx, iw), corner(h - y, sy, ih));
                const xform m = xform(sx, 0, 0, sy, x + at(s_x, axis::x), y + at(s_y, axis::y)).then(s.place);
                if (!cut(s)) return false;
                place(m, 0);
                // (a damaged one shows as far as it goes)
                const gfx_result r = sink->picture(*e.image, coord_rect(from.x, from.y, to.x, to.y), s.opacity);
                if (r != gfx_result::invalid_format && r != gfx_result::io_error && r != gfx_result::not_supported && !keep(r)) return false;
            }
        }
        close();
        return skip_rest() && next();
    }

    // ---- clips ----

    bool a_clip() {
        if (!open(hash_of("clipPath"))) return false;
        clip_path* const c = static_cast<clip_path*>(remember(sizeof(clip_path)));
        if (c == nullptr) return false;
        // (one that goes by the box of what it clips isn't read: nothing finds it)
        const bool by_box = !e.user_units && (e.set & g_clip_units) != 0;
        new (helpers::place{c}) clip_path{clips, by_box ? 0 : e.id, geometry(alloc), e.own, 0, fill_rule::non_zero, false};
        clips = c;
        clipping = c;
        while (node() != ml_node_type::element_end) {
            if (node() != ml_node_type::element) {
                if (!next()) return false;
                continue;
            }
            const uint32_t tag = hash_tag(markup().value());
            if (is_shape(tag) ? !a_shape(tag) : !skip_element()) return false;
        }
        clipping = nullptr;
        if (c->any) {
            c->shape = static_cast<geometry&&>(shape);
            shape = geometry(alloc);
        }
        close();
        return next();
    }
    static bool is_shape(uint32_t tag) {
        switch (tag) {
            case hash_of("path"):
            case hash_of("rect"):
            case hash_of("circle"):
            case hash_of("ellipse"):
            case hash_of("line"):
            case hash_of("polyline"):
            case hash_of("polygon"): return true;
            default: return false;
        }
    }

    // ---- use ----

    // Goes over the file for what its use elements name, and then for where that is: two
    // passes, once, and only for a file that has some.
    bool find_links() {
        if (d.m_links != nullptr) return true;
        void* const m = alloc.allocate(alloc.state, sizeof(links), alignof(links));
        if (m == nullptr) return fail(gfx_result::out_of_memory);
        d.m_links = new (helpers::place{m}) links();
        void* const memory = alloc.allocate(alloc.state, sizeof(reader), alignof(reader));
        if (memory == nullptr) return fail(gfx_result::out_of_memory);
        for (int pass = 0; pass < 2 && status == gfx_result::success; ++pass) {
            reader& r = *new (helpers::place{memory}) reader(*d.m_stream, text_location(1, 1, 0, 0));
            find_in(r.markup, pass == 1, d.m_links->items);
            r.~reader();
        }
        alloc.deallocate(alloc.state, memory, sizeof(reader));
        now_reading->in.resume();
        return status == gfx_result::success;
    }
    void find_in(ml::ml_reader_ex<64>& m, bool places, list<target>& items) {
        bool wanted = false;
        text_location at;
        for (uint32_t left = 1; left != 0 && m.read() && int(m.node_type()) > 0 && m.node_type() != ml_node_type::eof;) {
            if (m.node_type() == ml_node_type::element) {
                at = m.location();
                wanted = places || hash_tag(m.value()) == hash_of("use");
            } else if (wanted && m.node_type() == ml_node_type::attribute) {
                const uint32_t h = hash_of(m.value());
                if (places ? h != hash_of("id") : h != hash_of("href") && h != hash_of("xlink:href")) continue;
                uint32_t id = places ? k_hash : 0;
                while (m.read() && m.node_type() == ml_node_type::attribute_content) {
                    for (const char* c = m.value(); *c != 0; ++c) {
                        if (is_space(uint8_t(*c))) continue;
                        if (id == 0) {
                            if (*c != '#') break;
                            id = k_hash;
                        } else {
                            id = hash_add(id, uint8_t(*c));
                        }
                    }
                }
                target* t = items.items;
                target* const end = t + items.count;
                while (t != end && t->id != id) ++t;
                if (!places) {
                    if (id != 0 && t == end && !items.add(alloc, target{id, false, text_location()})) (void)fail(gfx_result::out_of_memory);
                } else if (t != end && !t->found) {
                    t->found = true;
                    t->at = at;
                    left = 0;
                    for (uint32_t i = 0; i < items.count; ++i) left += !items.items[i].found;
                }
            }
        }
    }
    bool a_use() {
        if (!open(hash_of("use"))) return false;
        if (e.link != 0 && !top().none && sink != nullptr) {
            const number x = at(s_x, axis::x), y = at(s_y, axis::y), w = at(s_width, axis::x, view_width), h = at(s_height, axis::y, view_height);
            const bool sized = e.given(s_width) || e.given(s_height);
            const uint32_t link = e.link;
            if (!find_links()) return false;
            const target* t = d.m_links->items.items;
            const target* const end = t + d.m_links->items.count;
            while (t != end && t->id != link) ++t;
            top().place = xform(k_one, 0, 0, k_one, x, y).then(top().place);
            // (one that's inside what it uses stops here)
            if (t != end && t->found && nested < 8) {
                if (++replays > 10000) return wrong(gfx_result::not_supported);
                void* const memory = alloc.allocate(alloc.state, sizeof(reader), alignof(reader));
                if (memory == nullptr) return fail(gfx_result::out_of_memory);
                reader* const before = now_reading;
                now_reading = new (helpers::place{memory}) reader(*d.m_stream, t->at);
                now_reading->in.jumps = jumps.items;
                now_reading->in.jump_count = jumps.count;
                ++nested;
                const bool good = replay(w, h, sized);
                --nested;
                now_reading->~reader();
                alloc.deallocate(alloc.state, memory, sizeof(reader));
                now_reading = before;
                now_reading->in.resume();
                if (!good) return false;
            }
        }
        close();
        return skip_rest() && next();
    }
    // the element the reader is at the start of, and all that's in it
    bool replay(number width, number height, bool sized) {
        const uint32_t outer = styles.count;
        if (!next()) return false;
        if (node() != ml_node_type::element) return wrong();
        const uint32_t tag = hash_tag(markup().value());
        if (tag != hash_of("symbol") && tag != hash_of("svg")) return an_element(tag) && (styles.count == outer || contents());
        if (!open(tag)) return false;
        if (tag == hash_of("svg") && !sized) {
            width = at(s_width, axis::x, width);
            height = at(s_height, axis::y, height);
        }
        return inside(width, height);
    }

    // ---- text ----

    // the font for a style; *out_face null when it isn't one of the file's
    const helpers::svg_font* font_of(const style& s, const face** out_face) const {
        const bool fallback = d.m_fallback.pictures != nullptr || (d.m_fallback.outlines != nullptr && d.m_fallback.outlines->initialized());
        const face* best = nullptr;
        int32_t least = 0;
        for (const face* f = d.m_faces; f != nullptr; f = f->next) {
            if (s.family != 0 ? f->family != s.family : fallback) continue;
            const int32_t off = (math::abs)(int32_t(f->weight) - int32_t(s.weight)) + (f->italic != s.italic ? 2000 : 0);
            if (best == nullptr || off < least) {
                best = f;
                least = off;
            }
        }
        *out_face = best;
        if (best != nullptr) return &best->font;
        return fallback ? &d.m_fallback : nullptr;
    }
    // the size of a raster font's to measure by: the smallest that's no smaller, or its biggest
    static fixed24_8 size_of(const font& f, int32_t wanted) {
        fixed24_8 best = fixed24_8::from_raw(math::clamp<int32_t>(wanted >> 8, 256, 262144));
        for (size_t i = 0, n = f.sizes(); i < n; ++i) {
            const fixed24_8 one = f.size_at(i);
            const bool enough = one.raw >= wanted >> 8;
            if (i == 0 || (enough ? best.raw < wanted >> 8 || one.raw < best.raw : best.raw < wanted >> 8 && one.raw > best.raw)) best = one;
        }
        return best;
    }
    // a glyph that's a picture: only filled
    bool draw_picture(const style& s, const helpers::svg_font& f, int32_t codepoint, const extent* box) {
        if (sink == nullptr || s.opacity == 0 || s.place.biggest() == 0 || s.fill.kind == paint_kind::none || s.fill_opacity == 0) return true;
        if (!cut(s)) return false;
        place(s.place, fineness);
        const vector_paint* const v = paint_of(s.fill, s, alpha_of(s, s.fill_opacity), box);
        return v == nullptr || keep(f.draw(helpers::svg_glyph{f.pictures, codepoint, raw(pen_x), raw(pen_y), raw(from_16(s.font_size))}, *sink, *v, alloc));
    }
    // Goes over what text waits from the pen: drawing it, or only measuring
    bool walk(bool drawing, const extent* box) {
        for (uint32_t i = 0; i < pieces.count; ++i) {
            const piece& w = pieces.items[i];
            const style& s = w.how;
            pen_x = limit(pen_x + w.dx);
            pen_y = limit(pen_y + w.dy);
            const face* which;
            const helpers::svg_font* const chosen = font_of(s, &which);
            if (chosen == nullptr || s.font_size <= 0) continue;
            const vector_font_decoder* const font = chosen->outlines;
            const fixed24_8 measure = font == nullptr ? size_of(*chosen->pictures, s.font_size) : fixed24_8(1);
            const uint16_t em = font == nullptr ? uint16_t(1) : font->metrics().units_per_em;
            const int64_t advance = (int64_t(s.font_size) << 12) / em;  // a unit in the element's, 28 fraction bits
            const int32_t scale = limit32(shifted(s.font_size, fineness) / em);
            if (which != pen_face || s.font_size != pen_size) pen_glyph = 0;
            pen_face = which;
            pen_size = s.font_size;
            for (uint32_t at = w.start; at < w.end;) {
                // (the markup gives whole characters, in good UTF-8)
                const uint8_t lead = uint8_t(chars.items[at++]);
                int32_t c = lead < 0x80 ? lead : lead < 0xE0 ? lead & 31 : lead < 0xF0 ? lead & 15 : lead & 7;
                for (; at < w.end && (uint8_t(chars.items[at]) & 0xC0u) == 0x80u; ++at) c = c << 6 | (uint8_t(chars.items[at]) & 63);
                if (font == nullptr) {
                    font_glyph g;
                    const gfx_result r = chosen->pictures->glyph(measure, c, 0, &g);
                    if (r != gfx_result::success) return fail(r);
                    if (drawing && !s.none && !s.invisible && !draw_picture(s, *chosen, c, box)) return false;
                    pen_x = limit(pen_x + int64_t(g.advance.raw) * s.font_size * 16 / g.size.raw + from_16(s.spacing));
                    continue;
                }
                const uint32_t index = font->index(c);
                vector_glyph g;
                const gfx_result r = font->glyph(index, &g);
                if (r != gfx_result::success) return fail(r);
                if (pen_glyph != 0 && font->metrics().kerning) pen_x += font->kern(pen_glyph, index) * advance >> 8;
                pen_glyph = index;
                if (drawing && !s.none && !s.invisible) {
                    shape.clear();
                    glyph_pen into(shape, scale, raw(pen_x), raw(pen_y));
                    const gfx_result o = font->decode(index, into);
                    if (!keep(into.status) || !keep(o) || !keep(shape.close()) || !draw(s, box)) return false;
                }
                pen_x = limit(pen_x + (g.advance * advance >> 8) + from_16(s.spacing));
            }
        }
        return true;
    }
    // draws what waits, and forgets it
    bool say() {
        if (pieces.count != 0) {
            const style& s = pieces.items[0].how;
            extent box{0, 0, 0, 0, false};
            bool boxed = false;
            for (uint32_t i = 0; i < pieces.count; ++i) boxed = boxed || pieces.items[i].how.fill.kind == paint_kind::server || pieces.items[i].how.line.kind == paint_kind::server;
            if (s.where != anchor::start || boxed) {
                const number x = pen_x, y = pen_y;
                const uint32_t glyph = pen_glyph;
                const face* const f = pen_face;
                const int32_t size = pen_size;
                if (!walk(false, nullptr)) return false;
                const number wide = pen_x - x, start = s.where == anchor::end ? x - wide : s.where == anchor::middle ? x - wide / 2 : x;
                if (boxed) {
                    // its cells
                    const face* which;
                    const helpers::svg_font* const font = font_of(s, &which);
                    if (font != nullptr) {
                        number up = 0, down = 0;
                        if (font->outlines != nullptr) {
                            const vector_font_metrics m = font->outlines->metrics();
                            up = from_16(s.font_size) * m.ascent / m.units_per_em;
                            down = from_16(s.font_size) * m.descent / m.units_per_em;
                        } else {
                            const fixed24_8 measure = size_of(*font->pictures, s.font_size);
                            font_metrics m;
                            if (font->pictures->metrics(measure, &m) == gfx_result::success) {
                                up = from_16(s.font_size) * m.ascent.raw / measure.raw;
                                down = from_16(s.font_size) * m.descent.raw / measure.raw;
                            }
                        }
                        box = extent{raw(start), raw(y - up), raw(start + wide), raw(y + down), true};
                    }
                }
                pen_x = start;
                pen_y = y;
                pen_glyph = glyph;
                pen_face = f;
                pen_size = size;
            }
            if (!walk(true, boxed ? &box : nullptr)) return false;
        }
        pieces.count = 0;
        chars.count = 0;
        return true;
    }
    // where an element of text starts
    bool move_pen(number* out_dx, number* out_dy) {
        if (e.given(s_x) || e.given(s_y)) {
            const number x = at(s_x, axis::x), y = at(s_y, axis::y);
            const bool has_x = e.given(s_x), has_y = e.given(s_y);
            if (!say()) return false;
            if (has_x) pen_x = x;
            if (has_y) pen_y = y;
            pen_glyph = 0;
        }
        *out_dx += at(s_dx, axis::x);
        *out_dy += at(s_dy, axis::y);
        return true;
    }
    bool a_text() {
        if (!open(hash_of("text"))) return false;
        const uint32_t outer = styles.count;
        begin_shape();
        pen_x = pen_y = 0;
        pen_glyph = 0;
        spaced = true;
        space_due = false;
        number dx = 0, dy = 0;
        if (!move_pen(&dx, &dy)) return false;
        for (;;) {
            if (node() == ml_node_type::content) {
                const uint32_t start = chars.count;
                for (const char* c = markup().value(); *c != 0; ++c) {
                    if (is_space(uint8_t(*c))) {
                        if (!top().preserve) {
                            space_due = !spaced;
                            continue;
                        }
                        space_due = true;
                    }
                    if (space_due && !chars.add(alloc, ' ')) return fail(gfx_result::out_of_memory);
                    space_due = false;
                    spaced = is_space(uint8_t(*c)) && !top().preserve;
                    if (!is_space(uint8_t(*c)) && !chars.add(alloc, *c)) return fail(gfx_result::out_of_memory);
                }
                if (chars.count != start) {
                    if (!pieces.add(alloc, piece{top(), start, chars.count, dx, dy})) return fail(gfx_result::out_of_memory);
                    dx = dy = 0;
                    // from the left there's nothing to wait for
                    const style& s = top();
                    if (pieces.items[0].how.where == anchor::start && s.fill.kind != paint_kind::server && s.line.kind != paint_kind::server && !say()) return false;
                }
                if (!next()) return false;
            } else if (node() == ml_node_type::element) {
                const uint32_t tag = hash_tag(markup().value());
                if (tag != hash_of("tspan") && tag != hash_of("a")) {
                    if (!skip_element()) return false;
                    continue;
                }
                // (its place is the text's: it can't be moved)
                const xform place = top().place;
                if (!open(tag)) return false;
                top().place = place;
                if (!move_pen(&dx, &dy)) return false;
            } else if (node() == ml_node_type::element_end) {
                const bool done = styles.count == outer;
                if (done && !say()) return false;
                close();
                if (!next()) return false;
                if (done) return true;
            } else if (!next()) {
                return false;
            }
        }
    }

    // ---- the document ----

    // an svg's coordinates: its viewBox in a place of this size
    void view(number width, number height) {
        if (!e.has_box) {
            view_width = width;
            view_height = height;
            return;
        }
        number sx = over(width, e.box[2]), sy = over(height, e.box[3]);
        number x = 0, y = 0;
        if (!e.stretch) {
            sx = sy = e.slice == (sx > sy) ? sx : sy;
            x = (width - times(e.box[2], sx)) * e.align_x / 2;
            y = (height - times(e.box[3], sy)) * e.align_y / 2;
        }
        const xform m(sx, 0, 0, sy, limit(x - times(e.box[0], sx)), limit(y - times(e.box[1], sy)));
        top().place = m.then(top().place);
        view_width = e.box[2];
        view_height = e.box[3];
    }
    // reads to the first svg and into it, for the size it gives itself
    bool begin(size16* out_size) {
        do {
            if (!next()) return false;
        } while (node() != ml_node_type::element);
        if (hash_tag(markup().value()) != hash_of("svg")) return wrong();
        if (!open(hash_of("svg"))) return false;
        // a percentage is of whatever it's put in: no size
        auto own = [&](slot s) { return e.given(s) && e.at[s].in != unit::percent && e.at[s].value > 0 ? resolve(e.at[s], axis::both) : number(0); };
        number w = own(s_width), h = own(s_height);
        if (e.has_box) {
            if (w == 0 && h == 0) {
                w = e.box[2];
                h = e.box[3];
            }
            if (w == 0) w = over(times(h, e.box[2]), e.box[3]);
            if (h == 0) h = over(times(w, e.box[3]), e.box[2]);
        } else {
            // (what browsers use)
            if (w == 0) w = 300 * k_one;
            if (h == 0) h = 150 * k_one;
        }
        // it's as sharp at any size, so one too big for a picture is only shrunk
        const number full_width = w, full_height = h;
        xform shrunk;
        while (w > 32767 * k_one || h > 32767 * k_one) {
            w /= 2;
            h /= 2;
            shrunk.a /= 2;
            shrunk.d /= 2;
        }
        auto whole = [](number v) { return uint16_t(v <= k_one ? 1 : (v + k_one - 1 - k_one / 256) >> 20); };
        *out_size = size16(whole(w), whole(h));
        side = out_size->width > out_size->height ? out_size->width : out_size->height;
        top().place = top().place.then(shrunk);
        view(full_width, full_height);
        return true;
    }
    bool a_nested_svg() {
        if (!open(hash_of("svg"))) return false;
        const number w = at(s_width, axis::x, view_width), h = at(s_height, axis::y, view_height), x = at(s_x, axis::x), y = at(s_y, axis::y);
        top().place = xform(k_one, 0, 0, k_one, x, y).then(top().place);
        return inside(w, h);
    }
    // an svg's, or a symbol's, in a box of its own
    bool inside(number w, number h) {
        const number before_width = view_width, before_height = view_height;
        view(w, h);
        if (!contents()) return false;
        view_width = before_width;
        view_height = before_height;
        return true;
    }
    // Everything in the element that's open, and past its end. (Only an svg in an svg
    // comes back into this: a group is a level of styles.)
    bool contents() {
        const uint32_t outer = styles.count;
        while (status == gfx_result::success) {
            if (node() == ml_node_type::element_end) {
                if (hash_tag(markup().value()) != top().tag) return wrong();
                close();
                if (styles.count < outer) return outer == 1 || next();
                if (!next()) return false;
                continue;
            }
            if (node() != ml_node_type::element) {
                if (!next()) return false;
                continue;
            }
            if (!an_element(hash_tag(markup().value()))) return false;
        }
        return false;
    }
    // One of them: read, drawn and passed, but for a group, which is left open
    bool an_element(uint32_t tag) {
        if (is_shape(tag)) return top().none ? skip_element() : a_shape(tag);
        switch (tag) {
            case hash_of("g"):
            case hash_of("a"):
            case hash_of("switch"): return open(tag);
            case hash_of("defs"):
                if (!open(tag)) return false;
                top().none = true;
                return true;
            case hash_of("svg"): {
                if (nested >= 8) {
                    if (!d.m_lenient) return wrong(gfx_result::not_supported);
                    note();
                    return skip_element();
                }
                ++nested;
                const bool good = a_nested_svg();
                --nested;
                return good;
            }
            case hash_of("style"): return a_sheet();
            case hash_of("linearGradient"):
            case hash_of("radialGradient"): return a_gradient(tag);
            case hash_of("clipPath"): return a_clip();
            case hash_of("text"): return top().none ? skip_element() : a_text();
            case hash_of("use"): return top().none ? skip_element() : a_use();
            case hash_of("image"): return top().none ? skip_element() : an_image();
            default: return skip_element();
        }
    }
    int nested = 0;
};

namespace {
// a run in the decoder's memory: it's too big for a stack
template <typename Run, typename Fn>
gfx_result run_in(allocator& alloc, const svg_image_decoder& d, vector_image_sink* sink, Fn fn) {
    void* const memory = alloc.allocate(alloc.state, sizeof(Run), alignof(Run));
    if (memory == nullptr) return gfx_result::out_of_memory;
    Run& r = *new (helpers::place{memory}) Run(d, sink);
    fn(r);
    const gfx_result result = r.status;
    r.~Run();
    alloc.deallocate(alloc.state, memory, sizeof(Run));
    return result;
}
}  // namespace

void svg_image_decoder::free_embedded() const {
    destroy_all(m_faces);
    destroy_all(m_photos);
    m_whole = false;
}
void svg_image_decoder::free_links() const {
    if (m_links == nullptr) return;
    m_links->items.release(*m_alloc);
    m_links->~links();
    m_alloc->deallocate(m_alloc->state, m_links, sizeof(links));
    m_links = nullptr;
}
void svg_image_decoder::deinitialize() {
    free_embedded();
    free_links();
    m_size = size16(0, 0);
}
gfx_result svg_image_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    m_failed = false;
    m_location = text_location();
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    if (m_stream->seek(0) != 0) return gfx_result::io_error;
    size16 size(0, 0);
    const gfx_result r = run_in<run>(*m_alloc, *this, nullptr, [&](run& one) { (void)one.begin(&size); });
    if (r == gfx_result::success) m_size = size;
    return r;
}
gfx_result svg_image_decoder::decode(vector_image_sink& sink) const {
    if (!initialized()) return gfx_result::invalid_state;
    m_failed = false;
    m_location = text_location();
    if (m_stream->seek(0) != 0) return gfx_result::io_error;
    // (some of what's embedded could be missing, or half a search for links)
    if (!m_whole) {
        free_embedded();
        free_links();
    }
    const gfx_result r = run_in<run>(*m_alloc, *this, &sink, [&](run& one) {
        auto jump = [&](const embedded& f) { return f.where.to <= f.where.from || one.jumps.add(one.alloc, f.where) || one.fail(gfx_result::out_of_memory); };
        for (const face* f = m_faces; f != nullptr; f = f->next) {
            if (!jump(*f)) return;
        }
        for (const photo* f = m_photos; f != nullptr; f = f->next) {
            if (!jump(*f)) return;
        }
        one.first.in.jumps = one.jumps.items;
        one.first.in.jump_count = one.jumps.count;
        size16 size;
        (void)(one.begin(&size) && one.contents());
    });
    if (r == gfx_result::success) m_whole = true;
    return r;
}
}  // namespace gfx
