// gfx3 test harness. Tests are grouped by phase; each phase adds a test_*.cpp
// style block here (or a separate TU listed in CMakeLists.txt).
#include <filesystem>

#include <gfx.hpp>

#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

// ---- phase 0: harness and core plumbing -----------------------------------

TEST(core_version) {
    const gfx_version v = gfx::version();
    CHECK_EQ(v.major, 3);
    CHECK_EQ(v.minor, GFX_VERSION_MINOR);
}

TEST(core_endian) {
    // native must equal whichever concrete order the platform reports
    const uint16_t probe = 0x0102;
    uint8_t first;
    memcpy(&first, &probe, 1);
    const endian runtime = (first == 0x01) ? endian::big : endian::little;
    CHECK(runtime == endian::native);
}

TEST(harness_bmp_out) {
    // gradient sanity image; proves the output path works on this machine
    const bool ok = test::write_bmp("out/harness_gradient.bmp", 64, 32, [](int x, int y) {
        return 0xFF000000u | ((uint32_t)(x * 4) << 16) | ((uint32_t)(y * 8) << 8) | 0x40u;
    });
    CHECK(ok);
}

int main(int argc, char** argv) {
    std::error_code ec;
    std::filesystem::create_directories("out", ec);
    return test::run_all(argc > 1 ? argv[1] : nullptr);
    
}
