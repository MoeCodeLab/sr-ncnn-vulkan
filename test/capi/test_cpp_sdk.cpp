#include "sr_vulkan.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: "         \
                      << #cond << std::endl;                                      \
            return 1;                                                             \
        }                                                                         \
    } while (0)

static std::vector<uint8_t> read_file(const std::string& path)
{
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs)
        return {};
    std::streamsize sz = ifs.tellg();
    if (sz <= 0)
        return {};
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz))
        return {};
    return buf;
}

int main(int argc, char** argv)
{
    const std::string test_dir = (argc > 1) ? argv[1] : ".";

    CHECK(sr::abi_version() == SR_ABI_VERSION);
    CHECK(!sr::version().empty());

    const auto models = sr::model_list();
    CHECK(models.size() == SR_BUILTIN_MODEL_GROUP_COUNT);
    CHECK(models.front().index == SR_MODEL_WAIFU2X_CUNET_UP1X_DENOISE0X);

    const auto jpg = read_file(test_dir + "/0.jpg");
    CHECK(!jpg.empty());

    auto pr = sr::probe(jpg.data(), jpg.size());
    CHECK(pr.ok());
    CHECK(pr.format() == "jpg");
    CHECK(pr.width() > 0 && pr.height() > 0);

    auto raw = sr::decode_raw(jpg.data(), jpg.size(), 48, 0, 0, -1, "rgb", 8);
    CHECK(raw.ok());
    CHECK(raw.channels() == 3);
    CHECK(raw.size() == static_cast<size_t>(raw.width()) * static_cast<size_t>(raw.height()) * 3u);

    auto conv = sr::convert(jpg.data(), jpg.size(), "webp", 32, 32);
    CHECK(conv.ok());
    CHECK(conv.format() == "webp");
    CHECK(conv.out_width() == 32 && conv.out_height() == 32);

    /* Move semantics check */
    sr::TaskResult moved = std::move(conv);
    CHECK(moved.ok());
    CHECK(moved.data() != nullptr);
    CHECK(conv.data() == nullptr);

    /* AnimDecoder RAII */
    sr::AnimDecoder anim(moved.data(), moved.size(), 0, 0, 0, -1, "rgba");
    CHECK(static_cast<bool>(anim));
    auto snap = anim.snapshot();
    CHECK(snap.is_valid() && snap.width() == 32 && snap.height() == 32);
    auto frame = anim.next_frame();
    CHECK(frame.is_ok() && frame.pixels() != nullptr && frame.width() == 32 && frame.height() == 32);
    auto eof_frame = anim.next_frame();
    CHECK(eof_frame.is_eof());

    /* ScopedRuntime in sync-only CPU mode + process_raw bypass */
    {
        sr::ScopedRuntime runtime;
        CHECK(runtime.start(-1, 2, 0, 0, 0) == SR_OK);

        std::vector<uint8_t> rgb_in(16u * 16u * 3u, 128u);
        auto raw_out = sr::process_raw(
            rgb_in.data(), rgb_in.size(),
            16, 16, 3,
            SR_MODEL_NONE,
            0.0f, 32, 32, 8, 0);
        CHECK(raw_out.ok());
        CHECK(raw_out.out_width() == 32 && raw_out.out_height() == 32);
        CHECK(raw_out.channels() == 3);
        CHECK(raw_out.size() == 32u * 32u * 3u);
    }
    CHECK(sr_c_get_lifecycle_state() == SR_STATE_UNINIT);

    /* Error path verification */
    const uint8_t garbage[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    auto bad = sr::probe(garbage, sizeof(garbage));
    CHECK(!bad.ok());
    CHECK(bad.error_code() == "unsupported");

    std::cout << "[C++ SDK] ALL TESTS PASSED (version=" << sr::version() << ")" << std::endl;
    return 0;
}
