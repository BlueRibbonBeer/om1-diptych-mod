# OM-1 Half-Frame Diptych Mod (`om1-diptych-mod`)

**面向运行 OM-1 II 移植固件的 `E14P` 实验机（基于 `om1-color-mod` FS1 5p-crop 基线），不适用于原厂 E143 v1.9 或其他机型。**

- **两次普通快门自动合成真全尺寸 `5184×3456` Q94 JPEG**：96 px 纯白边框与中缝、原图完整保留、DCF 2.0 Exif + `160×120` 内嵌缩略图、PlayDB 增量注册直接进相册查看。
- **双半屏分屏预览 + 高清自动回看**：第 1 张左实时取景 / 右哑光灰面板；拍完第 1 张后左半 `448×600`（TFT 1:1 零缩放，4×4 盒式滤波）定格高清预览 / 右半实时取景；第 2 张合成完直接在 `IMG2` 叠加层显示 `768×512` 自动回看约 2.5 s（屏蔽单张 RecView，按 `▶` 可进相册查看全尺寸原图）。
- **智能横竖屏自适应**：横握（`ori=1/3`）居中裁切精确 `3:4` 竖条；竖握（`ori=6/8`）满画幅 `4:3` 自动旋转 90° CW/CCW。
- **速度与交互（`v5.5` 真机已验证）**：进入 `3:4×2` 自动 `--warm` 预热 A53，A53 合成耗时 **`~1.45 秒`**（端到端 **`~1.8 秒`**）；定制 `[ ] [ ]` SCP/顶栏图标与 `3:4×2` 标签；非破坏性 `IMG2` 进度条；**完整触控对焦（Touch-AF）**。

详细硬件地址、钩子表、排障经验与 `DIPTLOG.TXT` 解码说明见 **[`a53_diptych/README.md`](a53_diptych/README.md)**。

---

## 仓库结构

| 路径 | 说明 |
| --- | --- |
| `a53_diptych/a53dipt64.c` | AArch64（Cortex-A53）双核 JPEG 解码/裁切/旋转/拼接/缩略图预览与 Q94 编码引擎 |
| `a53_diptych/build_a53dipt.py` | WSL 编译 `a53dipt64.elf` 并与 `a53send.elf` 打包为 `DIPTA53.DAT` |
| `a53_diptych/DIPTA53.DAT` | 打包后的 A53 运行载荷（44,581 B，随 SD 卡部署至 `DIPTYCH/DIPTA53.DAT`） |
| `a53_diptych/dp_boot.s` | Section 1 冷启动安全蹦床与链式钩子（图标/字符串/AF/Store M/时钟/IMG2/TH/RecView/`hook_cz1`/`hook_cz2`） |
| `a53_diptych/dp_a53.inc` | Section 6 后台任务、PlayDB/DCF 增量注册、Direct-DMA 文件读取与 A53 IPC |
| `a53_diptych/dp_osd.inc` | 非破坏性 `IMG2` 状态胶囊、进度条、双半屏灰板/定格预览与合成自动回看渲染 |
| `a53_diptych/dp_e14p.ld` | E14P 链接脚本与已验证固件符号地址 |
| `a53_diptych/build_e14p_a53.py` | 构建并校验 E14P 刷卡固件（`DCOLYMP/E1439999.BIN` + `DIPTYCH/DIPTA53.DAT`） |
| `a53_diptych/test_dp_a53_cpu.mjs` | MN10300 机器码单元测试套件（**17/17**） |
| `a53_diptych/README.md` | 完整技术文档、版本演进与排障笔记 |
| `build_diptych.py` | 共用 OE 容器加解密、行表补丁与 Section 2 菜单/图标注入工具（被 `build_e14p_a53.py` 调用） |
| `generate_diptych_icons.py` / `diptych_icons.json` | 定制 OSD type-11 双框图标生成器与数据（`0x7fd0..0x7fd2`） |
| `SESSION_HANDOFF.md` | 当前 `v5.5` 里程碑交接摘要 |

---

## 基线依赖与构建验证

- 输入基线：`../om1-color-mod/out-fs1/E1431900-fs1-ccwheel-5p-crop.BIN`（SHA-256 `688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81`）
- A53 打包依赖（仅重编 `a53dipt64.c` 时需要）：`../Nostalgia-OM/tools/a53_bench/a53send.elf` 与 WSL `aarch64-linux-gnu-gcc`

```bash
# 1. 仅在修改 a53dipt64.c 后重新编译打包 DIPTA53.DAT
wsl -u root --exec bash -c "cd /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych && python3 build_a53dipt.py"

# 2. 构建并校验 E14P 刷卡包（加 --check-only 仅校验不输出发布包）
python a53_diptych/build_e14p_a53.py

# 3. 运行 MN10300 单元测试（17/17）
wsl -u root --exec node /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych/test_dp_a53_cpu.mjs
```

---

## SD 卡部署（`v5.5`）

将 `out/to-card-a53-v55/` 下两个文件复制至 SD 卡根目录对应路径并校验 SHA-256：

| SD 卡路径 | 大小 | SHA-256 |
| --- | ---: | --- |
| `DCOLYMP/E1439999.BIN` | 240,517,120 B | `65cb8db5f48a73b4c643a96f4a411796148a3b6726d95db2d06649b9adbbc271` |
| `DIPTYCH/DIPTA53.DAT` | 44,581 B | `148ce3f2f6ab6184a01ab1442f9bf5b7da0a28fb56a71922790d3829b120e423` |
