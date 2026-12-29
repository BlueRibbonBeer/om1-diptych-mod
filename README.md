# OM-1 Half-Frame Diptych Mod (`om1-diptych-mod`)

**支持 OM-1 双血统（OM-1 II 移植版 `E14P` 与原厂 OM-1 v1.9 `E143`），纯 Python 一键构建（无需 WSL / 编译器），同时兼容原版基线与衍生改版（含/不含 `CCWheel-5P` / `Crop Modes`）。**

- **两次普通快门自动合成真全尺寸 `5184×3456` Q94 JPEG**：96 px 纯白边框与中缝、原图完整保留、DCF 2.0 Exif + `160×120` 内嵌缩略图、PlayDB 增量注册直接进相册查看。
- **双半屏分屏预览 + 高清自动回看**：第 1 张左实时取景 / 右哑光灰面板；拍完第 1 张后左半 `448×600`（TFT 1:1 零缩放，4×4 盒式滤波）定格高清预览 / 右半实时取景；第 2 张合成完直接在 `IMG2` 叠加层显示 `768×512` 自动回看约 2.5 s（屏蔽单张 RecView，按 `▶` 可进相册查看全尺寸原图）。
- **智能横竖屏自适应**：横握（`ori=1/3`）居中裁切精确 `3:4` 竖条；竖握（`ori=6/8`）满画幅 `4:3` 自动旋转 90° CW/CCW。
- **速度与交互（`v5.8` 双血统纯 Python 版）**：基于 `v5.7`（E14P 真机全通）新增原厂 `E143 v1.9` 与 `E14P` 原版基线支持；进入 `3:4×2` 自动 `--warm` 预热 A53，A53 合成耗时 **`~1.45 秒`**（端到端 **`~1.8 秒`**）；定制 `[ ] [ ]` SCP/顶栏图标与 `3:4×2` 标签；非破坏性 `IMG2` 进度条；完整 Touch-AF；第二张拍完无横条花屏直进回放；`WARM A53` 期间切出画幅右侧 UI 立即消失；OK 进超级菜单稳定。

详细硬件地址、钩子表、排障经验与 `DIPTLOG.TXT` 解码说明见 **[`a53_diptych/README.md`](a53_diptych/README.md)**。

---

## 仓库结构

| 路径 | 说明 |
| --- | --- |
| `patch_firmware.py` | **纯 Python 一键入口**：自动识别 `E14P` / `E143`（原版或衍生改版）、动态洞区重定位并输出刷卡包 |
| `a53_diptych/build_diptych_mod.py` | 双血统纯 Python 注入器（双段重定位、动态钩子链、行表/菜单/图标扩展） |
| `a53_diptych/asm_diptych.sh` | WSL 双血统汇编、静态栈帧/`exreg1` 审计与 `prebuilt*.json` 生成脚本 |
| `a53_diptych/prebuilt.json` / `prebuilt_e143.json` | 预编译载荷与两段重定位清单（零外部编译依赖） |
| `a53_diptych/dp_e14p.ld` / `dp_e143.ld` | `E14P` 与 `E143 v1.9` 链接脚本与已验证符号表 |
| `a53_diptych/a53dipt64.c` | AArch64（Cortex-A53）双核 JPEG 解码/裁切/旋转/拼接/缩略图预览与 Q94 编码引擎 |
| `a53_diptych/build_a53dipt.py` | WSL 编译 `a53dipt64.elf` 并与 `a53send.elf` 打包为 `DIPTA53.DAT` |
| `a53_diptych/DIPTA53.DAT` | 打包后的 A53 运行载荷（44,581 B，随 SD 卡部署至 `DIPTYCH/DIPTA53.DAT`） |
| `a53_diptych/dp_boot.s` | Section 1 冷启动安全蹦床与链式钩子（图标/字符串/AF/Store M/时钟/IMG2/TH/RecView/`hook_cz1`/`hook_cz2`） |
| `a53_diptych/dp_a53.inc` | Section 6 后台任务、PlayDB/DCF 增量注册、Direct-DMA 文件读取与 A53 IPC（含双血统 `dp_dma_xfer`） |
| `a53_diptych/dp_osd.inc` | 非破坏性 `IMG2` 状态胶囊、进度条、双半屏灰板/定格预览与合成自动回看渲染 |
| `a53_diptych/test_dp_a53_cpu.mjs` | MN10300 机器码单元测试套件（**20/20**，含 E143 分支） |
| `a53_diptych/README.md` | 完整技术文档、版本演进与排障笔记 |
| `build_diptych.py` | 历史共用工具（保留供兼容参考） |
| `generate_diptych_icons.py` / `diptych_icons.json` | 定制 OSD type-11 双框图标生成器与数据（`0x7fd0..0x7fd2`） |
| `SESSION_HANDOFF.md` | 当前 `v5.8` 里程碑交接摘要 |

---

## 一键构建（纯 Python，无需 WSL）

```bash
# 支持：原版 OM-1 II 移植版 (E14P)、原版 OM-1 v1.9 (E143) 及同源衍生改版
python patch_firmware.py <path/to/OM1-2-PORT-VERSION_or_OLY_E_143_1900_or_MOD.BIN>
```

输出目录默认 `out/`：
- `out/E1431900-<lineage>-diptych.BIN`
- `out/to-card-diptych/DCOLYMP/E1439999.BIN`
- `out/to-card-diptych/DIPTYCH/DIPTA53.DAT`

开发者重编与验证：

```bash
# 仅在修改 a53dipt64.c 后重新编译打包 DIPTA53.DAT
wsl -u root --exec bash -c "cd /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych && python3 build_a53dipt.py"

# 仅在修改 .s / .inc / .ld 后重新生成双血统 prebuilt*.json（含 exreg1 与栈帧 0/0 审计）
wsl -u root --exec bash /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych/asm_diptych.sh all

# 运行 MN10300 单元测试（20/20，覆盖 E14P + E143）
node a53_diptych/test_dp_a53_cpu.mjs
```

---

## 已验证基准刷卡包（`v5.7` E14P 真机全通）

- `out/to-card-a53-v57/DCOLYMP/E1439999.BIN`（240,517,120 B）：`e0bebdd38c80b81a9d12c9116acef2e66dd87b0be2dcd8e5f97c697ef2dc8984`
- `out/to-card-a53-v57/DIPTYCH/DIPTA53.DAT`（44,581 B）：`148ce3f2f6ab6184a01ab1442f9bf5b7da0a28fb56a71922790d3829b120e423`
