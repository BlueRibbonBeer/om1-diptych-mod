# OM-1 Half-Frame Diptych Mod (`om1-diptych-mod`)

为 **OM-1**（同时支持 `E14P` OM-1 II 移植版/衍生版 与 `E143` 原厂 v1.9）构建的半格拼图（左右双 3:4 + 纯白间距）固件模块。

## 当前主线：线路 1 · v0.31 E14P 原生多重曝光诊断

这版基于 FS1 5p-crop，仅观察原厂双张多重曝光，不添加 `Diptych 3:4` 菜单，不生成拼图。已做离线验证，尚未真机测试。事件 1268 走 `CombineBayer`，句柄 `+0x14` 是单字节类型字段，不是像素地址。详见 [ISP 定位记录](docs/PHASE2_ISP_MAP.md#2-e14p-route-1-v031)。

```bash
python -I -B tools/route1_trace.py
python -I -B route1/build.py
python -I -B tests/test_dipt31.py
node tests/test_route1_cpu.mjs
```

诊断镜像在 `out/route1/`，**不是**旧 `out/to-card/`。仅限匹配的 E14P 实验环境。真机验证前备份卡内资料和同名文件，确认有可靠恢复方案。每次开机首次原厂双张多重曝光合成时，探针尝试在卡槽 1 根目录写入 `DIPT31.BIN`（312 字节，同名覆盖）。确认原厂照片正常保存、回放，再将采样文件复制到电脑。第二次换场景前须保留第一份并重启相机。比较命令：`python -I -B tools/parse_dipt31.py sample1.BIN sample2.BIN`。

## 历史版本：v0.2（以下为早期菜单实现，构建方法不适用于 v0.31）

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
