<div align="center">

# OldPE — MCPE 0.8.1 Web & Standalone OpenXR VR

**让经典的 Minecraft Pocket Edition 0.8.1 在现代浏览器与 VR 一体机中重生**

[![License: LGPL v3](https://img.shields.io/badge/License-LGPL_v3-blue.svg)](LICENSE)
[![Platform: WebAssembly](https://img.shields.io/badge/Web-WebAssembly_%2B_WebGL-4ade80)](#网页端web-edition)
[![Platform: OpenXR VR](https://img.shields.io/badge/VR-Quest_3_%2F_PICO_4_(OpenXR)-38bdf8)](#vr-一体机端standalone-vr-edition)
[![Release](https://img.shields.io/github/v/release/fwz233-RE/OldPE?label=VR%20APK&color=f59e0b)](https://github.com/fwz233-RE/OldPE/releases/latest)

**网页端（PC / 手机浏览器打开即玩）** 与 **独立 VR 端（Meta Quest / PICO 一体机 90 FPS 原生立体渲染）** 共享同一套持久化多人生存服与账号系统，支持跨端同服联机。

<br/>

<a href="https://www.fwz233.com/vrmcpe/">
  <img src="docs/play-button.svg" alt="立即联机开玩" height="46" />
</a>

</div>

---

## 项目简介

**OldPE** 是基于开源社区项目 [MCPE-0.8.1](https://github.com/oldminecraftcommunity/MCPE-0.8.1)（C++ 客户端引擎）与 [NostalgiaCore](https://github.com/oldminecraftcommunity/NostalgiaCore)（PHP 多人服务端）深度融合与扩展构建的跨平台复古 Minecraft PE 0.8.1 生态项目：

- **🌐 网页端（WebAssembly + WebGL）**：将完整 MCPE 0.8.1 C++ 引擎通过 Emscripten 与 `gl4es` 编译为浏览器原生 Wasm，PC 端支持鼠标锁定 + 键鼠操作，手机浏览器支持原版触控 D-Pad 与中文输入法，**无需下载客户端，打开网页即可联机**。
- **🥽 VR 一体机端（Android ARM64 + OpenXR）**：无需串流 PC，原生运行在 **Meta Quest 3 / 3S / 2 / Pro** 与 **PICO 4 / 4 Ultra / Neo 3（PICO OS 5.9+）** 上。支持 6DoF 头部追踪、双目立体 90 FPS 渲染、头控十字准星、双手纯透明 3D 腕部 HUD、3D 悬浮界面激光交互、虚拟键盘与 **基于 GitHub Releases 的应用内自动检查更新与一键下载安装**。
- **🔥 原创玩法扩展（网页端 & VR 端完全同步）**：在保留 0.8.1 经典原汁原味手感的基础上，完整扩展了 **地狱 Roguelike 异世界**（自定义 3D 魔物、永久猩红血雨、熔核领主 Boss 双技能、猩红血果）、**唱片机与 12 张经典唱片空间音频**、**动态晴雨雷暴天气** 等丰富玩法。

---

## 实机画面展示

### 🥽 VR 一体机端（Quest 3 实机录屏截图）

| 跨端多人日落同服（头控十字准星 + 3D 云层） | 90 FPS 双手纯透明 3D 腕部 HUD（血量 / 帧率 / 延迟 / 坐标 / 快捷栏） |
| :---: | :---: |
| ![VR 多人日落](docs/screenshots/vr-sunset-mp.jpg) | ![VR 腕部 HUD](docs/screenshots/vr-wrist-hud.jpg) |

| 悬浮 3D 工作台界面 + 手柄激光点选 | 唱片机空间播放 + 彩色像素音符粒子 | 手持 3D 经典唱片与动态火焰 |
| :---: | :---: | :---: |
| ![VR 工作台激光交互](docs/screenshots/vr-workbench-ui.jpg) | ![VR 唱片机音符](docs/screenshots/vr-jukebox-notes.jpg) | ![VR 手持唱片](docs/screenshots/vr-music-disc.jpg) |

### 🌐 网页端（桌面浏览器 / 移动端触控 / 服主后台）

| MCPE 原生像素风账号登录入口 | 浏览器原生 Wasm 主菜单 |
| :---: | :---: |
| ![网页端登录页](docs/screenshots/web-login.jpg) | ![网页端主菜单](docs/screenshots/web-title.jpg) |

| PC 桌面端浏览器 3D 实机渲染 | 浏览器多人联机同服 |
| :---: | :---: |
| ![网页端桌面实机](docs/screenshots/web-gameplay.jpg) | ![网页端多人联机](docs/screenshots/web-multiplayer.jpg) |

| 手机浏览器原生触控界面 | 服主 Web 管理后台（世界控制 / 备份回档 / 账号与日志） |
| :---: | :---: |
| ![网页端手机触控](docs/screenshots/web-mobile.jpg) | ![服主管理后台](docs/screenshots/web-admin.jpg) |

---

## VR 一体机端（Standalone VR Edition）

### 下载与安装

直接前往本仓库的 **[GitHub Releases](https://github.com/fwz233-RE/OldPE/releases/latest)** 下载最新的通用安装包 `oldpe-vr-x.y.z.apk`（Quest 与 PICO 通用，单 APK 自动识别头显）：

```bash
# 通过 ADB 安装到 Quest / PICO（也可直接用 SideQuest 或头显自带文件管理器安装）
adb install -r oldpe-vr-1.5.4.apk
```

- **支持设备**：
  - **Meta Quest 3 / Quest 3S / Quest 2 / Quest Pro**
  - **PICO 4 Ultra / PICO 4 / PICO Neo 3**（需 PICO OS 5.9.0 及以上，支持标准 Khronos OpenXR 加载器；同时兼容普通安卓手机平面触控回退运行）
- **首次登录**：打开游戏后，使用手柄激光在虚拟键盘上登录或注册 OldPE 账号（与网页端账号完全互通），登录一次后自动保存登录态。

### VR 核心特性

- **原生 OpenXR 高帧率立体渲染**：
  - 优先启用高通 Adreno 瓦片内零带宽 `GL_EXT_multisampled_render_to_texture` MSAA，声明 `Rec.709 / sRGB` 色域，消除偏色与显存回写瓶颈，Quest 3 / PICO 4 Ultra 稳跑 **90 FPS**。
  - 按头显 GPU 档位自动适配默认画质：XR2 Gen 2（Quest 3 / 3S / PICO 4 Ultra）默认 `4× MSAA` + `Far (192 格)` 视距；XR2 Gen 1（Quest 2 / PICO 4 / Neo 3）自动匹配 `2× MSAA` + `Normal (128 格)` 视距。
  - 将 `gl4es` 固定管线着色器升级为 **GLSL ES 3.00 + `centroid` 质心插值**，根治 MSAA 下方块图集边缘溢色杂点；启用球面径向雾（`GL_EYE_RADIAL_NV`）与双眼非对称视锥，转头看天空云层零闪烁变形。
- **直觉化双模交互**：
  - **局内游玩**：视野正中央提供随头显转动、按命中距离自动双目汇聚的 **MC 原生纯透明十字准星**；支持真实挥手挖矿/挥剑、物理下蹲潜行、房间尺度走动（保留完整着地物理与卡墙防眩晕遮黑）。
  - **双手纯透明 3D 腕部 HUD**：取消遮挡视线的矩形悬浮面板与聊天灰底，直接将**聊天消息 + 紧凑快捷栏**纯透明渲染在**左手腕上方**，将**红心血量 + 护甲/氧气 + 实时 FPS / 网络延迟 / 坐标 / 手持物品名**纯透明渲染在**右手腕上方**。
  - **菜单 / 背包 / 工作台 / 箱子 / 聊天 / 登录**：自动弹出世界空间 3D 面板并切换为**手柄激光指针**，内置防吞字、悬停高亮、长按连删的 3D 像素虚拟键盘与射线防抖死区。
- **基于 GitHub Releases 的应用内自动更新**：
  - 启动时后台自动查询 `https://api.github.com/repos/fwz233-RE/OldPE/releases`，发现新版本 APK 时在主菜单与暂停页自动提示并点亮金色 `Update vX.Y.Z!` 像素角标。
  - 也可在 **`Account & HUD` → `Check Updates`** 手动检查更新；支持在原生 MCPE 像素对话框中实时显示下载进度条，校验 APK 完整性后直接拉起 Android 系统安装器完成原地升级。

### VR 手柄按键一览

| 按键 / 动作 | 局内功能 | 界面 / 菜单功能 |
| :--- | :--- | :--- |
| **头部注视（十字准星）** | 瞄准方块、生物、交互目标与射箭方向 | — |
| **右扳机 `R-Trigger` / 挥手** | 挖掘方块 / 攻击生物 | 激光点击确认 |
| **右侧握 `R-Grip`** | 放置方块 / 开箱子、工作台、熔炉 / 吃东西、拉弓 | — |
| **`A`（右手）** | 跳跃 / 游泳上浮 / 创造模式双击起飞与上升 | 激光点击确认 |
| **`B`（右手）** | 潜行蹲下 / 创造模式下降 | 返回 / 关闭当前界面 |
| **`Y`（左手）** | 打开 / 关闭 **背包** | 关闭当前界面 |
| **`X`（左手）** | 打开 **聊天**（弹出虚拟键盘） | — |
| **`Menu`（左手菜单键）** | 打开 **暂停菜单**（含在线玩家与实时地图） | 返回上一级 |
| **左扳机 / 左侧握** | 快捷栏下一格 / 上一格（附触觉震动） | — |
| **左摇杆 / 按下左摇杆** | 前后左右移动 / 丢弃当前手持物品 | 滚动列表 |
| **右摇杆左右 / 上下 / 按下** | 30° 舒适瞬转 / 创造飞行升降 / 校准身高与重置菜单位置 | 滚动列表 / 重置面板位置 |

---

## 网页端（Web Edition）

- **纯浏览器运行 MCPE 0.8.1 C++ 引擎**：Emscripten + WebAssembly + `gl4es`（WebGL）+ OpenAL（Web Audio API）+ 客户端 VAO 渲染批处理加速。
- **PC 与手机自适应体验**：
  - **桌面端**：Pointer Lock 鼠标锁视角、`WASD` 移动、滚轮/数字键切栏、`E` 开关背包、`T`/`/` 聊天、桌面虚拟像素指针。
  - **移动端**：自动切换原版触控摇杆与原生 `||` 暂停键，透明代理系统输入法完美支持**中文聊天与中文告示牌**。
- **游戏内原生扩展界面**：
  - 全部采用 MCPE 原生 `Touch::TButton` / `Touch::THeader` 像素组件：集成 `Web Settings`（FPS/网络延迟开关、全屏切换、切换账号）、暂停菜单内置**在线玩家列表 + 实时 2D 世界地图**、新版客户端上线自动弹出金色刷新提示。
- **完整账号、管理后台与发版通知**：
  - SQLite 持久化账号体系（`scrypt` 加盐哈希、防爆破限流、单端登录踢下线、服主/管理员/封禁体系），与 VR 端完全共用同一账号与背包存档。
  - 配套 Web 服主管理后台：服务端状态监控、一键昼夜/公告/存盘/重启、定时世界备份与一键回档、账号管理、实时控制台日志、大版本更新邮件订阅推送（运维侧代码闭源保管）。

---

## 共享原创玩法系统（网页端 & VR 端互通）

| 玩法模块 | 内容亮点 |
| :--- | :--- |
| **地狱 Roguelike 异世界** | 完整实装动画地狱传送门（ID 90）与穿梭屏幕特效；程序化生成地狱堡垒与探险结构；地狱专属**永久猩红血雨**与**死亡不掉落**；5 种原创 3D 建模发光地狱魔物（焦炭骷髅、硫磺苦力怕、炼狱猪人狂战、灰烬行尸、熔岩毒蛛）；**熔核猪人领主 Boss**（红圈预警「血雷天罚」+ 可跳躲「熔核震地波」）；全新**猩红血果**（0.8 秒极速食用、瞬回 + 持续回血 + 抗火护盾 + 残血动态掉率平衡）。 |
| **唱片机与 12 首经典唱片** | 原生唱片机方块（ID 84，8 木板 + 1 钻石合成）与全套 12 张经典唱片（ID 460–471）；支持多人 3D 距离衰减与立体声声像、中途进服自动进度同步、彩虹像素 `Now Playing` 横幅与飘升音符粒子；完整生存获取闭环（骷髅射杀苦力怕、怪物掉落、刷怪笼、地狱宝箱与 Boss）。 |
| **主世界动态天气** | 晴天 / 雨天 / 雷暴自动循环与指令控制，程序化生成多变体像素雨雪、分叉闪电、雷声及屋顶挡雨闷音效果。 |

---

## 系统架构

```mermaid
flowchart LR
    subgraph Clients["跨端客户端（共用同一账号与同一世界）"]
        Web["🌐 网页端\nMCPE-0.8.1 (Wasm)\ngl4es -> WebGL | OpenAL -> WebAudio"]
        VR["🥽 VR 一体机端 (Quest / PICO)\nMCPE-0.8.1 (ARM64 OpenXR)\ngl4es (GLES3 Centroid) | OpenAL Soft\nGitHub Releases 自动更新器"]
    end

    subgraph Gateway["Node.js 网关与管理层"]
        Auth["账号与会话管理\nSQLite + scrypt"]
        Bridge["WS <-> RakNet UDP 桥接"]
        Admin["服主后台 / 定时备份 / 邮件推送"]
    end

    subgraph Server["服务端"]
        NC["NostalgiaCore (PHP)\n持久化主世界 + 地狱 Roguelike\n唱片机 / 天气 / Boss / 玩法修复"]
    end

    Web <-->|"HTTPS / WebSocket"| Bridge
    VR <-->|"HTTPS / WebSocket"| Bridge
    Web -.->|"登录 / 状态"| Auth
    VR -.->|"登录 / 状态"| Auth
    Bridge <-->|"本地 RakNet UDP (127.0.0.1:19132)"| NC
    Admin <--> NC
```

---

## 仓库目录结构

本仓库开源了 OldPE 的全部非敏感客户端引擎代码、VR OpenXR 源码、上游修改补丁与说明文档（**不包含**私有运营网关/发信服务/后台管理代码、服务器地址配置、运行期数据库、密钥证书或任何 Mojang 版权游戏贴图/音频资源）：

```text
OldPE/
├── README.md                  # 项目介绍与展示文档
├── LICENSE                    # GNU LGPL v3.0 开源协议
├── THIRD_PARTY_LICENSES.md    # 上游与第三方开源组件协议清单
├── docs/screenshots/          # 网页端与 VR 端实机截图
├── patches/                   # 对上游项目的全部源码改动补丁
│   ├── mcpe-0.8.1.patch       # MCPE-0.8.1 客户端扩展、VR 渲染适配与 Bug 修复
│   ├── nostalgiacore.patch    # NostalgiaCore 地狱 Roguelike、唱片机、天气与联机修复
│   └── gl4es.patch            # gl4es VAO 批处理加速与 GLSL ES 3.00 centroid MSAA 修复
├── engine-patches/            # Web 与 VR 共用的 MCPE 引擎覆盖层（UI / 音频 / 天气 / 传送门 / 唱片机等）
├── vr-android/                # Android / OpenXR VR 平台层（渲染、手柄交互、虚拟键盘、GitHub 自动更新器）
│   ├── src/                   # C++ OpenXR 运行时、VR 游戏循环、3D 腕部 HUD、JNI 更新器
│   ├── java/                  # 纯 Android SDK 更新辅助类（ApkProvider / OldPEUpdater）
│   ├── AndroidManifest.xml    # Quest + PICO 通用 VR 清单声明
│   └── CMakeLists.txt         # Android ARM64 原生构建配置
├── web/public/                # 网页端像素风游戏前端入口（index.html）
└── scripts/                   # Wasm 与 VR APK 构建打包脚本
```

---

## 开源协议与致谢

本项目基于以下核心开源项目融合构建：

- **[NostalgiaCore](https://github.com/oldminecraftcommunity/NostalgiaCore)** — GNU Lesser General Public License v3.0 (`LGPL-3.0`)
- **[MCPE-0.8.1](https://github.com/oldminecraftcommunity/MCPE-0.8.1)** — The Unlicense (Public Domain)
- **[gl4es](https://github.com/ptitSeb/gl4es)** — MIT License
- **[OpenAL Soft](https://github.com/kcat/openal-soft)** — GNU LGPL v2.0+
- **[Opus (libopus)](https://github.com/xiph/opus)** — BSD-3-Clause
- **[Khronos OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK)** — Apache License 2.0

遵循上游 `NostalgiaCore` 的开源协议要求，本仓库整体采用 **[GNU Lesser General Public License v3.0 (LGPL-3.0)](LICENSE)** 协议开源，并将全部上游修改以标准补丁形式完整公开于 [`patches/`](patches/) 目录。详见 [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)。

> **免责声明**：Minecraft 与 Minecraft: Pocket Edition 是 Mojang Synergies AB / Microsoft Corporation 的注册商标。本项目为社区技术研究与复古体验保存项目，与 Mojang / Microsoft 无任何官方关联；本仓库不分发任何受版权保护的原版游戏贴图、音效或音乐文件。
