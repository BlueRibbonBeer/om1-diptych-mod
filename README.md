# OM-1 Half-Frame Diptych Mod (`om1-diptych-mod`)

## 当前主线（真机已验证）：[`a53_diptych/`](a53_diptych/README.md) · E14P A53 + PlayDB/DCF `v5.5`

**面向运行 OM-1 II 移植固件的 E14P 实验机（基于 `om1-color-mod` FS1 5p-crop 基线），不适用于原厂 E143 v1.9。**

- **两次普通快门自动合成真全尺寸 `5184×3456` Q94 JPEG**（96 px 纯白边框与中缝、原图完整保留、DCF 2.0 Exif + `160×120` 内嵌缩略图、PlayDB 增量注册直接机内回放）。
- **双半屏分屏预览 + 高清自动回看**：第 1 张左实时/右哑光灰，第 2 张左 `448×600` 1:1 定格高清预览/右实时取景（Tier-2 `hook_dp_th @ 0x601e9d88`）；合成完直接在 `IMG2` 层叠加 `768×512` 4×4 抗锯齿自动回看约 2.5 s（屏蔽单张 RecView，按 `▶` 可进相册查看全尺寸原图）。
- **智能横竖屏自适应**：横握（`ori=1/3`）居中裁切精确 `3:4` 竖条；竖握（`ori=6/8`）满画幅 `4:3` 自动旋转 90° CW/CCW。
- **速度与交互（真机已验证）**：进入 `3:4×2` 自动 `--warm` 预热 A53，A53 合成耗时 **`~1.45 秒`**（端到端 **`~1.8 秒`**）；定制 `[ ] [ ]` SCP/顶栏图标与 `3:4×2` 标签，非破坏性 `IMG2` 进度条，**完整触控对焦（Touch-AF，链式 `hook_cz1`/`hook_cz2` 修复 `CapThr_ThroughImage` `8 → 1`）**。
- **验证状态**：**17/17** MN10300 CPU 测试 + `om-emu --sec-ready` 实时启动与 `0x60c04392` 边界表验证全部通过，已上机验证触控对焦与高清预览/回看。
- 详细架构、E14P 硬件地址、排障经验、日志解码与构建命令见 **[`a53_diptych/README.md`](a53_diptych/README.md)**。

---

## 历史归档：Route 1（以下 v0.36–v0.2 仅作参考，非当前主线）

以下记录保留早期 Route 1（MN10300 原生 Bayer/预览路线）文档。

---

## 线路 1 · v0.36 三阶段诊断

**状态：已构建并通过 CPU 模拟，尚待真机验证。** [研究交接](docs/RESEARCH_HANDOFF.md) · [原厂调用链与采样协议](docs/PHASE2_ISP_MAP.md#3-v036-observation-protocol) · [探针源码](route1/probe36.s)

**固件交付约定：** 每次生成可刷写固件后，统一覆盖 `out/to-card/DCOLYMP/E1439999.BIN`，带版本号的镜像另存于 `out/route1/`。复制前核实版本，不要把 `build/` 下的 `.bin` 当成升级包。

### 实机操作：一次开机，两组双曝光，四次快门

仅在有恢复方案并备份卡内资料后测试。使用默认 **4:3**、MF 和固定曝光。选择原厂**多重曝光**，不是多重对焦。先移走卡槽 1 根目录已有的同名记录，避免误读上次结果。

1. **第一组采样**：第一张盖镜头盖，第二张拍明亮、有纹理的场景。等待原厂合成和保存。此时数据只在 RAM，卡上没有新文件是正常的。
2. **第二组写卡**：不要关机或拔卡。重新启用双张多重曝光，任拍两张，等待保存。探针在第二组进入合成时写出**第一组**的记录，每次开机只尝试一次。
3. 将卡槽 1 根目录的 `DIPT36.BIN` 复制到 `om1test/`。即使数据不完整也请保留。若相机出现异常，停止测试。

```bash
python -I -B tools/parse_dipt36.py om1test/DIPT36.BIN
```

文件固定 **560 字节**，大小不能证明采样成功。先看 `submit`、`success`、`clean`：`NOT OBSERVED` 表示没记录到该阶段；其他非 `sampled` 状态表示到了观察点，但检查未通过。即便全部采到，也不能据此断言输出缓冲区可写。

### 开发与验证

在项目根目录执行。需要 Python 3.11+、WSL 的 MN10300 binutils、Node.js、相邻 `../om-emu` 及 `../om1-color-mod/out-fs1/` 下匹配的 FS1 5p-crop 基线。构建脚本核对输入容器与主块指纹。

```bash
python -I -B route1/build.py --check-only  # 编译、链接、核对差异，不发布固件
node tests/test_route36_cpu.mjs          # 三阶段机器码模拟；文件接口为桩
python -I -B route1/build.py             # 生成版本镜像并覆盖固定刷卡副本
```

当前验证记录：17 个探针 CPU 场景通过，16 份模拟记录可解析。离线 C 引擎未链接进诊断版。在同一份 `DIPT34.BIN` 上，优化前后输出 7,680 字节一致，MN10300 模拟步数从 902,160 降到 597,788（−33.7%），不是相机实测耗时。

## v0.35 离线 Bayer 拼接

[共用 C 引擎](c_engine/bayer35.c) 按 RAW12 每组 10 像素、16 字节处理。同相位双线性插值、顺时针旋转，直接写入调用者提供的独立输出区。输入和目标有效区必须同 CFA 原点、偶数偏移，目标与两输入不可重叠。目标中缝码值由调用者提供，尚未验证显影白色。全尺寸用合成图案验证；实机输入仅为 v0.34 的两块 80×48 局部样本。没有写入相机或生成 v0.35 刷机包。

```bash
wsl -u root --exec bash c_engine/build_bayer35.sh
node tests/test_bayer35_cpu.mjs
python -I -B tests/verify_bayer35.py
python -I -B tools/route1_trace.py
```

依赖 `om1test/DIPT34.BIN`、WSL GCC/ASan、MN10300 工具链、相邻的 `om-emu`、E14P 基线主块及 Pillow。输出 `build/bayer35/patch.raw` 和 `out/preview35/diptych.png`。实拍测试为保留整块样本使用 36×60 + 8 + 36×60；全尺寸测试使用 2520×3360 + 120 + 2520×3360。`build/bayer35/test.bin` 是 CPU 仿真程序，不能刷机。

## 历史采样版：v0.34 E14P 原生多重曝光诊断

这版基于 FS1 5p-crop，采集原厂双张多重曝光的 Bayer 句柄及 Bank 0 分配信息，不添加 `Diptych 3:4` 菜单，不生成拼图。已取得真机双帧样本，96 行填充边界符合预期。事件 1268 走 `CombineBayer`，句柄 `+0x14` 是单字节类型字段，不是像素地址。详见 [ISP 定位记录](docs/PHASE2_ISP_MAP.md#2-e14p-route-1-v035)。

```bash
python -I -B tools/route1_trace.py
python -I -B tests/test_dipt31.py
# 使用保留的 build/route1-v34 链接产物
node tests/test_route1_cpu.mjs
```

仅限匹配的 E14P 实验环境，测试前备份资料并确认有恢复方案。每次开机首次双张多重曝光合成时，探针在卡槽 1 根目录尝试写入 `DIPT34.BIN`（同名覆盖）。第一张盖镜头盖，第二张让清晰的斜向明暗边界通过画面正中心，建议 MF、固定曝光。完整文件 15784 字节；跳过采样或分配失败时仅 424 字节，亦可解析。确认原厂照片保存和回放正常，复制文件至 `om1test/`。

```bash
python -I -B tools/parse_dipt31.py om1test/DIPT34.BIN
# 完整记录可选导出（需要 Pillow；输出文件不得已存在）
python -I -B tools/parse_dipt31.py om1test/DIPT34.BIN --preview out/preview34
```

每帧取连续 48 行，每行中央 80 像素，按 8576 字节行距、16 字节 10 个 RAW12 像素的假设解包。`*_raw.png` 保留 12 位数值，`*_preview.png` 共用对比度拉伸。亮暗与位置奇偶统计不能单独证明 CFA 排列。解析器兼容 v0.31–33。

## 历史版本：v0.2（以下为早期菜单实现，构建方法不适用于 v0.34）

### 已实现并通过静态校验的内容
1. **Image Aspect（画幅选择，设定 269）菜单入口**
   - 占用未使用的隐藏值 **`8`**（原厂：`1,3,2,4,9`；Crop Modes：`5,6,7`），追加 **`Diptych 3:4`**（字符串 `0x7f80`）。
   - 已同步扩展并重定位至 Section 2（`0x6070b400`，906 B，`END2 -> 0x6070b790`）：
     - `VR / vlist`：`[1, 3, 2, 4, 9, 5, 6, 7, 8]`（9 项）
     - `RR / rmap`：新增 `(8, 1)`，映射回原生 **4:3 全传感器**
     - `SR`（`sr_a` / `sr_b`）与 `SCP` 单元列表：扩至 9 项（暂借安全的 `4:3` 图标）
     - `Menu[0..2]` 与 `ia_rec`（画幅选择界面）：扩至 10 项，末尾显示 `Diptych 3:4`
     - `RT` 尺寸表（L / M / S1 / S2）：`L=5160×3360`、`M=3200×2084`、`S1=2560×1666`、`S2=1600×1042`
2. **双血统 MN10300/AM33 汇编模块**（[`diptych.s`](./diptych.s) / [`diptych_e14p.ld`](./diptych_e14p.ld) / [`diptych_e143.ld`](./diptych_e143.ld)）
   - 使用 WSL `/root/binutils-2.43` 完整汇编、链接（`--emit-relocs`）并生成 `.text`（496 B）与 `.hook_str`（6 B）。
2. **无冲突链式字符串钩子（`hook_str`）**
   - 注册独立 UTF-16LE 字符串段 **`0x7f80..0x7f86`**（避开 Q-LUT `0x7f10..13` 与 Crop Modes `0x7f68..6a`）：
     - `0x7f80`: `Diptych 3:4`
     - `0x7f81`: `Half-Frame 1/2`
     - `0x7f82`: `Half-Frame 2/2`
     - `0x7f83`: `White Gap`
     - `0x7f84`: `Stitch Ready`
     - `0x7f85`: `Rotate 90°`
     - `0x7f86`: `Cancel Half`
   - 未命中时自动链式转发给既有钩子（`dp_str_next`，如 `om1-color-mod` 的 `cr_str` 或 Q-LUT），原厂基线则回放原始 6 字节指令。
3. **状态机与 3:4 几何计算核心**
   - 默认参数：单张 **`2520×3360`**（严格 3:4）、纯白中缝 **`120 px`**（~4.76%）、成品 **`5160×3360`**。
   - 导出汇编子程序：`dp_reset_state`、`dp_record_shot`、`dp_get_label_id`、`dp_compute_geom`。
4. **已逆向记录的 E14P 图像管线锚点（供 Phase 2 使用）**
   - `DSP_MULTI_EXP_LV`: xref `0x606ed052` (str `0x606f63c7`)
   - `RECVIEW_MULTIEXP_AFTER_COMBINE`: xref `0x60cb2c9a` (str `0x60ebc160`)
   - `EditImageOverlay::adjustGain`: xref `0x6035f130` (str `0x60ded851`)
   - `Format JPG422_ROTATE180` / `YCC444_PLANE_ROTATE90`: str `0x60641697` / `0x606416c3`

### 构建方法
```bash
# 1. 重新汇编（WSL）
wsl -u root bash /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/asm_diptych.sh all

# 2. 注入并打包（支持官方基线或已注入 om1-color-mod 的改版）
python build_diptych.py <path/to/BASE_OR_MOD.BIN>
```

### ⚠️ 验证边界与后续 Phase 2
- **当前已验证**：AM33 汇编/链接、ELF 重定位、洞界/魔法字/几何断言、链式 `hook_str` 跳转、`OE\x14\x30` 容器结构与校验。
- **尚未在真机测试，且 v0.1 尚未接管拍摄/ISP/JPEG/分屏实时取景**：
  - 实拍“定格左半边 + 实时取景右半边”与“全传感器 3:4 旋转缩放拼图写卡”属于 Phase 2（需继续逆向 `CapMex_MultiExposure` / `DSP_MULTI_EXP_LV` / `EditImageOverlay` / `RecView` 缓冲区结构并在真机上逐步验证）。
