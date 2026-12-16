// The fragment programs the game was seen to draw with the vertex program's instanced variant
// (pipeline.h, repeats), by the FNV-1a of their GLSL as the program list names them (shaderlist.h,
// Program::glsl_hash): a start that links the pairs before play (shader_link.h, Args::pairs; no
// handheld does since 2026-12-16) links the instanced pairs of these, not of the whole list. 94 programs, measured on 2026-12-15 on the PC with the app's settings
// (PICA_REPLAY_PAIR_LOG, tools/shader-usage.py): 18098 runs of tools/scene-sweep.py, the
// maintainer's 10 recordings and the pairs the RG DS logged; docs/architecture/06-graphics.md
// ("How many of the pairs the game draws") has how sure that is.
//
// The hashes are of the GLSL text. A change of the translation (runtime/pica/combiner.cpp and
// what it calls) changes them: tests/rom/checks/shader-list.sh then fails, and until the table is
// measured again such a start links every instanced pair, as if there were no table.
#pragma once

#include <stdint.h>

namespace shader_link {

constexpr uint64_t kSeenInstanced[] = {
    0x0294fbf9e8f7c1f1u, 0x087c063b67ab37c7u, 0x093c14df184ee6d5u, 0x0af73ce12b580764u,
    0x0cd334fb4f299eecu, 0x0e7aa84d0e926e33u, 0x11c83f105ce0c90bu, 0x151c2b30a7a39792u,
    0x172f1efc4f6abdcau, 0x1c22127999178627u, 0x27b268fcf02573ebu, 0x27daf474b063fff4u,
    0x2d412683945a17bcu, 0x32938138074e6dcau, 0x37e8bd08705042bfu, 0x396e556c09bdd05au,
    0x3ac9bb59421b87eau, 0x42139b5f9600bef8u, 0x4333e71aa84f8fadu, 0x4359b434728af831u,
    0x45bbf19afb822b59u, 0x4793001a55b4db78u, 0x4ac13aa1a28ecd6bu, 0x4ad6fdfb055ad4f6u,
    0x4bd17b36a9e3a593u, 0x4e7ed9170830abcdu, 0x5530a97b428ef0d6u, 0x597d5ed84bed38c1u,
    0x5e53567bbc9f672au, 0x6bf9a4fc09f3cc8bu, 0x6c7c46c3fc92a99eu, 0x6e21a0a51375745fu,
    0x6ef405d24bbfbd06u, 0x72b059265bc63a51u, 0x75958b14b077b75fu, 0x76ddc33f74bb651fu,
    0x798a2ce50bf0e094u, 0x7addf77e0fe5a76bu, 0x7b1583b8ded2404au, 0x7bb3836a2c6fe4ebu,
    0x7c75c52feda751bcu, 0x7f2fb00a9d0cd25cu, 0x850b94a335b8d75au, 0x851fc7e5aa16db2du,
    0x85894e7779529b48u, 0x894d168109036d3au, 0x8b1d914cbe87c645u, 0x8cc932571dfe8f76u,
    0x8f93c152290f8c85u, 0x9282d1ea6f9cda16u, 0x93ceb5cb29618a1au, 0x977a3debbaacb4b2u,
    0x983c3cef2413c921u, 0x997b5f6ddcf7ae4cu, 0x9b7c6687baf8ade3u, 0x9c1947afe502b942u,
    0xa0e35c66d6468f07u, 0xa2da7fcc247fa3a1u, 0xa727d71a36cad200u, 0xaa66934c698cb9eeu,
    0xabd562636057884cu, 0xabda158174b46868u, 0xabf8fe44ae3fbe2fu, 0xac93daa8659708c8u,
    0xb5d279bdcc936817u, 0xb66f9568adeb1615u, 0xbd02e930df030279u, 0xc5d89e83fbb42955u,
    0xcc3d13391d3273e9u, 0xd0b54062cb5ad286u, 0xd0d0340ef632d17au, 0xd1197c1e4386891cu,
    0xd229447526c60beeu, 0xd2b899d1a57e0d96u, 0xd4dbd48bdd73b551u, 0xd786af97a2dc4e80u,
    0xd834ad3163670d81u, 0xd94007388f7132fbu, 0xdda3fb718837149bu, 0xe1707da791682dccu,
    0xe2dc1fa3edead671u, 0xe3095d53e5233193u, 0xe35785b11a25ea5du, 0xe6b17b8d8ae5c330u,
    0xe73ba85fffb4652eu, 0xe9410df4ba91f15bu, 0xea6986599897520cu, 0xee78896b5fbc375au,
    0xef1b5e638e03f894u, 0xf4198b6cbf9c8d85u, 0xf5b5f7dc79d98d33u, 0xf6e7fe530aefaecau,
    0xf755d5253ed64b1eu, 0xf9651a44753b1b78u,
};
constexpr uint32_t kSeenInstancedCount = sizeof kSeenInstanced / sizeof kSeenInstanced[0];

}  // namespace shader_link
