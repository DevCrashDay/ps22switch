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
    {"hw_fs_dec_opaque", "frag", 1664u, 25u, 0u, false, "78f3ecbcf6713b9946608aee157f7a9676202d568dda8c377c9aa54047b9dc53"},
    {"hw_fs_ct32", "frag", 4672u, 34u, 0u, false, "950fbf9753d6d15e8600bebbd61aaf8279e6a9944c9d9cb2d506ad8ea57c5882"},
    {"hw_fs_untex", "frag", 320u, 11u, 0u, false, "a3acee75cf9fc6500aabdca011dd7998276f1403c7adf8ba721f9b656b16ce25"},
    {"hw_fs_pass", "frag", 4928u, 35u, 0u, false, "e5ea2433ac8e706edc96c873d0a43d0a68997dc18cd301549e1c5e050d575a1d"},
    {"hw_fs_fail", "frag", 4928u, 35u, 0u, false, "37d74fffd5a28ce3dd90f253229d451ea9c545dfd32cf7bce075b2fbe1f7042c"},
    {"hw_fs_dec_pass", "frag", 1792u, 26u, 0u, false, "96a4d0ad7178e457a1dd113a47a654487555870c0d00cd345baa9e6019ca1644"},
    {"hw_fs_dec_fail", "frag", 1792u, 26u, 0u, false, "48a91330b20dc36ee595042e68f388b544d5e435427bc3e3a99693bb5970c871"},
    {"hw_load_depth", "frag", 448u, 6u, 0u, false, "a9037101992a303e89daa4735df200c6c3f52df8bbfeb892f00250bd0305db2c"},
    {"hw_load_color", "comp", 576u, 10u, 2048u, false, "1e4c58b72aa66261ed20a5a14f6cadb39d154ea9cb08cddc38ddb25816a8b97a"},
    {"hw_load_color_pg", "comp", 640u, 10u, 2048u, false, "92223e42cb520b05f43e6ec064f58a7ae1e403802ef0610a2f2aba2463be79f2"},
    {"hw_writeback", "comp", 1152u, 8u, 2048u, false, "f31290a40568b5efe3d372567b9cdc441758e5852a664877eba9d66f59999b51"},
    {"hw_writeback_pg", "comp", 1216u, 10u, 2048u, false, "0f719cac141a23791b5e12f5e03fbd8f190bf620f0e245aa04fbf10d14861bae"},
    {"hw_writeback_depth", "comp", 896u, 7u, 2048u, false, "3d414b9bd83e4bb9717565c65caddbea5e1cfc9b680f1d7938e53675832285c3"},
    {"upload", "comp", 1792u, 11u, 2048u, false, "5f4dbbfab1c49bfc6a40d9f1cfac893237474a1f0a9fb2d59b04d2ddec5f3f68"},
    {"copy_read", "comp", 1216u, 7u, 2048u, false, "4c3a31dbcf0fb443efc422ce16d1e22619982a25bc0caa0fb9baa80a72380698"},
    {"copy_write", "comp", 1280u, 8u, 2048u, false, "5324574fefd300aff836b4aea77d667516b0fb8e15528684f90d268abf4ea565"},
    {"load_clut", "comp", 7488u, 23u, 2048u, false, "947338ee3229b875f800f227c266fd9e4f243f14968451619227618399c23f6a"},
    {"display", "comp", 2304u, 8u, 2048u, false, "2b5217fce0e67bd0a9553912214bd170f9483f885710ddb3d38b3182e79c2109"},
    {"decode", "comp", 832u, 21u, 2048u, false, "ac23597e70fb305cd57be0934788920434f6703d879808b70969a3fedb318349"},
    {"snapshot", "comp", 192u, 5u, 2048u, false, "9224ed951cd49f00112efe78c3fe88131f44ff46e0d68cb22a96156cadc7fa46"},
    {"resolve", "comp", 128u, 4u, 2048u, false, "3228e0a35d0b67fd40d36ee901e6d50bacfc77128a01df15f219c7b6d47a476e"},
    {"vs", "vert", 192u, 6u, 0u, false, "471a53c3f41ce6c4f5793af787fbafc8ab034e2d950aee9790ff9e4a1e045919"},
    {"fs", "frag", 17024u, 98u, 0u, false, "bd5708ad168139ed03cc71a266923a5692ae66aec71a24f7ff0c1dfcd5d9664d"},
    {"fs_fast", "frag", 896u, 14u, 0u, false, "bb8eea9fb5806799395ed2098549ec5dfc035a739ae331d6029c52affaa790a0"},
    {"triangle_vs", "vert", 192u, 4u, 0u, false, "0ea1bb82b91bf359aaf1a7c4c71d2ea0a31581cac07893c7aa3d41560a557334"},
    {"triangle_fs", "frag", 128u, 4u, 0u, false, "cd4bcaf053181c009e72731d982e0b96121ca984247f590d7c1464ded909d523"},
};
inline constexpr std::size_t kDkshManifestCount = sizeof(kDkshManifest) / sizeof(kDkshManifest[0]);

}  // namespace ps2::gs::gpu::deko
