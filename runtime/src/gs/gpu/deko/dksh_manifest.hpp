// Made by scripts/wgsl_dksh.py: deterministic .dksh shader manifest (Phase 4 M1).
#pragma once

#include <cstddef>
#include <cstdint>

namespace ps2::gs::gpu::deko {

struct DkshManifestEntry {
    const char *name;
    const char *stage;
    std::uint32_t code_words;
    std::uint32_t gprs;
    std::uint32_t per_warp_scratch;
    bool early_z;
    const char *sha256;
};

inline constexpr DkshManifestEntry kDkshManifest[] = {
    {"hw_vs", "vert", 960u, 35u, 0u, false, "5c7cfd937b255eb1bd6213fcbdadbd95c85c1148aaa68b3aedeb504bd984bc8b"},
    {"hw_full_vs", "vert", 192u, 4u, 0u, false, "df6d128733734c30b714f7f60c942b4a3e4dc4e6a1d367e4a3635f366645088e"},
    {"hw_fs", "frag", 4928u, 35u, 0u, false, "0baa7c8440ab6cf61d18a3b43f416c74a9dd70191881b80521b40441246ba77c"},
    {"hw_fs_single", "frag", 4928u, 35u, 0u, false, "d646470d571094ae88ad8c94da462858a8f53ba45b0f2bce6fd106e7d6c0e7e1"},
    {"hw_fs_opaque", "frag", 4736u, 35u, 0u, false, "e79b979087207f6767a51bd8f7b1e8c9a92af59c90c4b9ac181bdeb529860a49"},
    {"hw_fs_single_opaque", "frag", 4736u, 35u, 0u, false, "313cb1aff4552cd719a9a66080e75cd03241a0a318221289ac924634136d98fd"},
    {"hw_fs_rt_opaque", "frag", 3136u, 34u, 0u, false, "52c075481d3a4c7f86ca311640a54b33d79a44658c084caab318ded440a1852f"},
    {"hw_fs_rt_single_opaque", "frag", 3072u, 34u, 0u, false, "7901131c4b2f313085f57a345c5cecfa5ec13da817a27f9048c3cdf67cbc77eb"},
    {"hw_fs_ct16_nearest", "frag", 832u, 21u, 0u, false, "f17cdf9d143569a04cfa2327bea753534973c1944a86e66e6b9c69cb9e38f98c"},
    {"hw_fs_dec_opaque", "frag", 1664u, 25u, 0u, false, "78f3ecbcf6713b9946608aee157f7a9676202d568dda8c377c9aa54047b9dc53"},
    {"hw_fs_ct32", "frag", 4672u, 34u, 0u, false, "950fbf9753d6d15e8600bebbd61aaf8279e6a9944c9d9cb2d506ad8ea57c5882"},
    {"hw_fs_untex", "frag", 320u, 11u, 0u, false, "a3acee75cf9fc6500aabdca011dd7998276f1403c7adf8ba721f9b656b16ce25"},
    {"hw_fs_pass", "frag", 4928u, 35u, 0u, false, "e5ea2433ac8e706edc96c873d0a43d0a68997dc18cd301549e1c5e050d575a1d"},
    {"hw_fs_fail", "frag", 4928u, 35u, 0u, false, "37d74fffd5a28ce3dd90f253229d451ea9c545dfd32cf7bce075b2fbe1f7042c"},
    {"hw_fs_dec_pass", "frag", 1792u, 26u, 0u, false, "96a4d0ad7178e457a1dd113a47a654487555870c0d00cd345baa9e6019ca1644"},
    {"hw_fs_dec_fail", "frag", 1792u, 26u, 0u, false, "48a91330b20dc36ee595042e68f388b544d5e435427bc3e3a99693bb5970c871"},
    {"hw_load_depth", "frag", 448u, 6u, 0u, false, "a9037101992a303e89daa4735df200c6c3f52df8bbfeb892f00250bd0305db2c"},
    {"hw_load_color", "comp", 896u, 10u, 2048u, false, "9ef0b95d835994445f22b836f25fc90bfaacab933614304564a9251509165b79"},
    {"hw_load_color_pg", "comp", 640u, 10u, 2048u, false, "92223e42cb520b05f43e6ec064f58a7ae1e403802ef0610a2f2aba2463be79f2"},
    {"hw_writeback", "comp", 2048u, 11u, 2048u, false, "0e354441aab94a48bc424c9d7bdbdc227bdad6f9d7a896faef4d19d7c81be5fb"},
    {"hw_writeback_pg", "comp", 1216u, 10u, 2048u, false, "c593de5d0299325727aad86575c0e2668585db67d9f8aabd7649fcc6a9a5a96e"},
    {"hw_writeback_depth", "comp", 832u, 7u, 2048u, false, "9fe12c5795d56ad8962008b94da077a45f728a4d12ce1ff74d14cf7b7d2186e1"},
    {"upload", "comp", 3776u, 17u, 2048u, false, "262c759390b09d8ad6dd1a13dd6621e4fb8a225533953971aca2b22771bdb92e"},
    {"copy_read", "comp", 1216u, 7u, 2048u, false, "0ded6d9cdce04078cdcbfaa14dacaa16ed5a26d0e7dcb654a3bec41dec23d5c4"},
    {"copy_write", "comp", 1280u, 8u, 2048u, false, "6f7284913f14a27280f70b99b4e9307f3edc4301512849d9b10c7f7d6b5dd05e"},
    {"load_clut", "comp", 7488u, 23u, 2048u, false, "37597c522a47e51599b1693a46a037e14da403748e34f0115bbfe1f5a5968577"},
    {"display", "comp", 2304u, 8u, 2048u, false, "7cc86412a1affb3afa888dd50b864701b92a882bc8633319a066d89b6f081045"},
    {"decode", "comp", 832u, 21u, 2048u, false, "a32dcd6fad060a7d8e02b8f9678d67649b3c1b92927b041d56eb9bee51973140"},
    {"snapshot", "comp", 192u, 5u, 2048u, false, "8565f3ff4c568bc811ad4014950e1deafe525a097105a165d45dea17b9edfa68"},
    {"resolve", "comp", 128u, 4u, 2048u, false, "ce907ceabbeef7ba18f96ee4a3153aff6b428078a0b45281192693b63c102007"},
    {"vs", "vert", 192u, 6u, 0u, false, "471a53c3f41ce6c4f5793af787fbafc8ab034e2d950aee9790ff9e4a1e045919"},
    {"fs", "frag", 17024u, 98u, 0u, false, "bd5708ad168139ed03cc71a266923a5692ae66aec71a24f7ff0c1dfcd5d9664d"},
    {"fs_fast", "frag", 896u, 14u, 0u, false, "bb8eea9fb5806799395ed2098549ec5dfc035a739ae331d6029c52affaa790a0"},
    {"triangle_vs", "vert", 192u, 4u, 0u, false, "0ea1bb82b91bf359aaf1a7c4c71d2ea0a31581cac07893c7aa3d41560a557334"},
    {"triangle_fs", "frag", 128u, 4u, 0u, false, "cd4bcaf053181c009e72731d982e0b96121ca984247f590d7c1464ded909d523"},
};
inline constexpr std::size_t kDkshManifestCount = sizeof(kDkshManifest) / sizeof(kDkshManifest[0]);

}  // namespace ps2::gs::gpu::deko
