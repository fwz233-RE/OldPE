# Third-Party Licenses & Upstream Attribution

OldPE builds upon and integrates the following open-source projects. All modifications made by OldPE to upstream repositories are published in [`patches/`](patches/) in accordance with their respective licenses.

| Project | Upstream Repository | License | Role in OldPE |
| :--- | :--- | :--- | :--- |
| **MCPE-0.8.1** | <https://github.com/oldminecraftcommunity/MCPE-0.8.1> | The Unlicense (Public Domain) | Core C++ client engine (compiled to WebAssembly & Android ARM64/OpenXR); OldPE modifications in [`patches/mcpe-0.8.1.patch`](patches/mcpe-0.8.1.patch) |
| **NostalgiaCore** | <https://github.com/oldminecraftcommunity/NostalgiaCore> | GNU LGPL v3.0 | PHP multiplayer survival server; OldPE gameplay extensions & fixes in [`patches/nostalgiacore.patch`](patches/nostalgiacore.patch) |
| **gl4es** | <https://github.com/ptitSeb/gl4es> | MIT License | OpenGL 1.x / GLES 1.1 fixed-function translation layer to WebGL / GLES 3.0; OldPE VAO & GLSL ES 3.00 centroid MSAA patches in [`patches/gl4es.patch`](patches/gl4es.patch) |
| **OpenAL Soft** | <https://github.com/kcat/openal-soft> | GNU LGPL v2.0+ | 3D positional audio backend for Android / VR |
| **Opus (libopus)** | <https://github.com/xiph/opus> | BSD-3-Clause | 16kHz VOIP voice codec compiled for Web (Wasm) and Android / VR |
| **Khronos OpenXR SDK** | <https://github.com/KhronosGroup/OpenXR-SDK> | Apache License 2.0 | OpenXR VR runtime headers & standard Android broker loader |
| **GLM** | <https://github.com/g-truc/glm> | MIT License | Math library bundled with MCPE-0.8.1 |
| **JsonCpp** | <https://github.com/open-source-parsers/jsoncpp> | MIT / Public Domain | JSON parsing bundled with MCPE-0.8.1 |
| **OpenAES** | <https://github.com/bitpay/OpenAES> | BSD-2-Clause | Encryption library bundled with MCPE-0.8.1 |
| **RakNet** | Bundled with MCPE-0.8.1 | BSD-style | BitStream / packet serialization |

## License Compatibility

Because OldPE combines and extends **NostalgiaCore** (GNU LGPL v3.0) alongside **MCPE-0.8.1** (Unlicense), this repository is distributed under the **GNU Lesser General Public License v3.0 (LGPL-3.0)** — see [`LICENSE`](LICENSE).

## Trademark & Asset Notice

Minecraft and Minecraft: Pocket Edition are trademarks of Mojang Synergies AB / Microsoft Corporation. OldPE is an independent community preservation & research project and is **not** affiliated with, endorsed by, or associated with Mojang or Microsoft. No copyrighted game textures, sounds, or music files are distributed in this Git repository.
