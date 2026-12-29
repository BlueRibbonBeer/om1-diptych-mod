# OM-1 (E14P & E143 v1.9) 双联画交接｜2026-12-29｜`a53_diptych` v5.8 双血统纯 Python 版

**`v5.7` 已在 E14P 真机全通；`v5.8`（版本头 `0x0067000e`）在此基础上新增原版 `E14P`、原版 `E143 v1.9` 及衍生改版的纯 Python 支持，并已并入 `om1-color-mod`。详细地址表与排障笔记见 [`a53_diptych/README.md`](a53_diptych/README.md)。**

## v5.8 新增与验证状态

- **双血统纯 Python 注入**：新增 `a53_diptych/dp_e143.ld`、`asm_diptych.sh`、`prebuilt.json`、`prebuilt_e143.json`、`build_diptych_mod.py` 与顶层 `patch_firmware.py`。零 WSL 依赖即可同时支持原版 `OM1-2-PORT-VERSION.BIN`（E14P）、原版 `OLY_E_143_1900_0000_0000.BIN`（E143）及已打 `CCWheel-5P` / `Crop Modes` 的衍生改版。
- **E143 关键 ABI 适配**：新增统一 `dp_dma_xfer` 封装（E143 32-bit `s2_dma_copy` `[d2,d3,a2,a3],56` vs E14P 64-bit `[d2,a2],64`），适配 `s2_pool_free`（帧 `32` vs `36`）与 `dp_th_dump`（`[a2,a3],12` vs `[d2,a2,a3],16`），并修复 `dp_ic_hook(0)` 与 `dp_sin_hook` 在原版 `next==0` 时的兜底分支（调用 `cr_ef`）。
- **静态栈帧审计**：E14P 与 E143 均 `overlaps=0 mismatches=0 funcs=182 calls=237`，零 `exreg1`。
- **MN10300 单元测试**：**20/20 通过**（含 Test 13 E143 分支与原版兜底校验）。
- **`om-emu --sec-ready` + OK→SCP 回归**：原版 E14P 与原版 E143（`GUI_STATE @ 0x60368ba0 == 0x0108`，`findings: []`，3/3 跨段全门控）均通过，按 OK 干净进入超级菜单且 `DP_OV_ON` 清零。

## v5.7 真机已验证功能

- **自动合成**：两次普通快门自动合成全尺寸 `5184×3456` Q94 双联画（96 px 纯白边框与中缝、原图保留、PlayDB 增量注册直接进相册查看），A53 合成耗时 **`1,453.3 ms`**（`LOAD_L=28.5 ms`, `DEC_R=973.0 ms`, `ENC_Q94=451.4 ms`）。
- **Tier-2 双半屏分屏预览**：第 1 张左实时 / 右哑光灰面板；第 2 张左 `448×600`（TFT 1:1 零缩放，4×4 盒式滤波）高清定格预览 / 右实时取景。
- **合成完取景层高清自动回看（无横条花屏）**：屏蔽单张 RecView（`dp_recview_hook @ 0x60c0b624`）；`v5.6` 起在 `REV`/预览 DMA 前先 `dp_ov_release` 消隐 `IMG2` 并在 `dp_free_pool`/`dp_write_log` 前先发布全屏回放（RecView OFF 跳过 `REV` DMA，`.Los_draw_gray` 切回灰底前消隐），约 2.5 s 后回到下一组取景（按 `▶` 可进相册查看全尺寸原图）。
- **`WARM A53` 即时切出**：`dp_th_tramp`、`dp_commit_image`、`dp_ov_sync`、`dp_clock_hook` 四层门控 `CR_A1 == 8`，且 `dp_prewarm_a53` 在 `a53_pwr_sync` 前后检查并干净退出，切出画幅后右侧拼图 UI 立即消失。
- **UI、图标与稳定 OK→SCP**：菜单背景透视已修复，画幅名精简为 `3:4×2`（`0x7f80`），SCP 与顶栏使用定制 `[ ] [ ]` 双框图标（`0x7fd0..0x7fd2`）；`v5.7` 全量修复 9 个函数 MN10300 栈帧重叠（`dp_ov_release` 等），彻底解决按 OK 进超级菜单卡死重启。
- **触控对焦（Touch-AF）**：链式新增 `hook_cz1`（`0x60c0439e` → `dp_za1` → `0x6034cde4`）与 `hook_cz2`（`0x60c02eac` → `dp_za2` → `0x6034cdf5`），为 `CapThr_ThroughImage`（`0x60c04392` / `getMovableArea` / `startTouchAF` / LV Zoom）补上 `8 → 1` 映射，已上机验证正常。

## 内存布局与验证状态

- `.dp_boot`：`0x60310b40..0x603110cc`（`1,420 B / 2,640 B`，Section 1，`END1` 不变）
- Section 2 菜单表与图标：`0x6070b400..0x6070c5f0`（`4,588 B`，`END2` 推进）
- `.dp_ext`：`0x60f42000..0x6102fa00`（`973,312 B / 995,328 B`，Section 6，`END6` 推进）
- 静态栈帧审计：`overlaps=0 mismatches=0 funcs=181 calls=235`。
- MN10300 单元测试：**19/19 通过**（含 Test 11 `dp_za1`/`dp_za2` 与 Test 12a/12b `v5.6/v5.7` 回归及 `dp_clock_hook` 全寄存器校验）。
- `om-emu --sec-ready`：冷启动正常（`errors: []`，审计仍为基线 6 条未门控跨段跳转）；两组 OK→SCP 回归（`DP_OV_ON=1` 与 `CR_A1=8 + DP_OV_ON=1`）均干净进入 `SS_MENU_LV/ID_ST_MENU_DTL_SCP` 且 `DP_OV_ON` 自动清零。

## 产物 SHA-256（`out/to-card-a53-v57/`，已部署 `E:\` 并回读校验一致）

- `DCOLYMP/E1439999.BIN` (`240,517,120 B`): `e0bebdd38c80b81a9d12c9116acef2e66dd87b0be2dcd8e5f97c697ef2dc8984`
- `DIPTYCH/DIPTA53.DAT` (`44,581 B`): `148ce3f2f6ab6184a01ab1442f9bf5b7da0a28fb56a71922790d3829b120e423`

## 后续可选增强

- 如需在自动回看期间直接放大/删除/翻页，可评估改为合成完自动切换进入真实相册回放，或增加半按快门提前关闭回看与时长配置。
- 可评估第 2 张实时取景时的 AF 对焦框坐标偏移显示。
