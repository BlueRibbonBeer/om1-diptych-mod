# OM-1 Dual-Lineage (`E14P` & `E143 v1.9`) Half-Frame Diptych Mod — A53 + PlayDB/DCF Edition (`v5.8`)

本目录是 `E14P` 半格拼图 Mod 的完整实现，基于 `om1-color-mod` 的 E14P FS1 5p-crop 基线构建，实现：

- **两次普通快门自动合成真全尺寸 `5184×3456` Q94 双联画**（原图保留、PlayDB 增量注册直接进相册查看）
- **Tier-2 硬件双半屏取景预览**：拍第 1 张前左半实时取景 / 右半哑光灰面板；拍完第 1 张后左半 `448×600` 1:1 定格第 1 张高清预览 / 右半实时取景
- **合成完取景层高清自动回看**：屏蔽单张原厂 RecView，第 2 张合成完毕后在 `IMG2` 叠加层展示 `768×512` 4×4 抗锯齿合成预览（约 2.5 s，按回放键 `▶` 可进相册查看全尺寸原图）
- **自定义UI 与图标**：紧凑画幅标签 `3:4×2`（`0x7f80`）、SCP / 顶栏定制 `[ ] [ ]` 双框图标（`0x7fd0..0x7fd2`）
- **模式预热 + 非破坏性 `IMG2` 进度条 + 完整触控对焦（Touch-AF）支持**

> **基线要求**：`om1-color-mod/out-fs1/E1431900-fs1-ccwheel-5p-crop.BIN`（E14P，SHA-256 `688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81`）。仅限匹配的 E14P 实验机，切勿刷入原厂 E143 v1.9 或其他机型。

---

## 版本演进与真机实测结果

| 版本 | 核心改进 | 真机实测（OM-1 E14P） |
| --- | --- | --- |
| `v1` | 双核 A53 64-bit 引擎 + PlayDB/DCF 增量注册 + 64-bit DMA | 首通成片（`P2090098/0101`）；A53 耗时 `5,688.2 ms`（`DEC=5,146.6 ms`, `ENC=540.0 ms`） |
| `v2` | NEON 13-bit 定点 IDCT + 智能横竖屏自适应裁切/旋转 + 中心 `3:4` 取景框线（`dp_gvf: 8→9`）+ `val=8` 升级满画幅 `4:3`（`5184×3888`） | A53 降至 `2,355.1 ms`（`DEC=1,922.4 ms`, `ENC=431.0 ms`）；框线与构图真机确认正常 |
| `v3` | `DRI=4` SWAR 扫标 + 2 核分段单图解码 + 零解码裁边跳过 + 第 1 张后台预解码（`DIPP → DIP2`）+ `cvac_ok` 缓存 | A53 降至 **`1,281.2 ms`**（`LOAD_L=27.3 ms`, `DEC_R=790.0 ms`, `ENC_Q94=463.6 ms`） |
| `v3.1` | Direct-DMA `OS_FOPEN("rd")` + 非缓存零 `FLUSH` 传输 + `USCLK`（`0x98900284`）微秒级分段打点（`PROF_US`） | 第 2 张 SD 读取 **`192.8 ms`（`51.8 MB/s`，提速 ~18×）**，热机第 2 张总耗时 **`1.78 秒`** |
| `v4.0` | 进入画幅模式 `val=8`（当时标签 `Diptych 3:4`）自动 `--warm` 预热 A53（零 DDR 池）+ 非破坏性 `IMG2` YUV422 状态胶囊与进度条 + 连拍 `N-1 → N` 补漏 + E14P 大端 `GUI_STATE=0x0108` 修正 | 开机第 1/2 组均 ~2 秒壁钟出图（`T_PRE=1,003.4 ms`, `T_RD=219.4 ms`, `T_RPC=1,472.4 ms`, `T_WR=130.1 ms`） |
| `v5.0 / v5.1` | Tier-2 硬件双半屏分屏取景（`hook_dp_th @ 0x601e9d88`）：第 1 张左实时/右灰板，第 2 张左定格/右实时；原子切换与无竞态 TH 视口 | 真机分屏预览跑通 |
| `v5.2` | 修复菜单背景透视实时取景、定制 `[ ] [ ]` 图标（`dp_ic_hook` + `dp_gvl` + `diptych_icons.json`）、画幅名精简为 `3:4×2`（`0x7f80`）、屏蔽单张 RecView（`dp_recview_hook @ 0x60c0b624`） | 真机 UI/菜单/图标正常 |
| `v5.3` | 新增合成后 `IMG2` 自动回看（`dp_review_publish`，门控用户原 `dp_recview_cfg`）+ `dp_gv`（`8 → 1`）12 处拍摄 GUI 重映射 | 自动回看生效 |
| `v5.4` | 预览/回看画质大升级：4×4 区域盒式滤波下采样，`PREV=448×600`（TFT 1:1 零缩放）与 `REV=768×512`；`DP_XFER_SZ` 收至 `128 KiB`，`dp_prev_buf` 扩至 `768 KiB`；修复 `dp_gc269` 栈帧尾跳 + 额外 7 处 AF/Touch-AF `gc269` 包装 + `JT 0x60e81f94[8]` | **清晰度真机已确认**（`LOAD_L=28.5 ms`, `DEC_R=973.0 ms`, `ENC_Q94=451.4 ms`, `TOTAL=1,453.3 ms`）；触控对焦仍无效 |
| `v5.5` | 修复真机触控对焦（Touch-AF）：链式新增 `hook_cz1`（`0x60c0439e` → `dp_za1` → `0x6034cde4`）与 `hook_cz2`（`0x60c02eac` → `dp_za2` → `0x6034cdf5`），为 `CapThr_ThroughImage` 补上 `8 → 1` 映射 | 触控对焦与高清预览/回看均正常 |
| `v5.6` | 修复两处显示缺陷：① 第 2 张合成完写入 `768×512`（1536 B stride）`REV` 与第 1 张写入预览前先 `dp_ov_release` 消隐 `IMG2`，并在 `dp_free_pool`/`dp_write_log` 之前先发布回放（RecView OFF 时跳过 `REV` DMA，`.Los_draw_gray` 从 `200`/`201` 返回灰底前先 `dp_ov_release`）；② 四层即时拦截 `CR_A1 != 8`（`dp_th_tramp`、`dp_commit_image`、`dp_ov_sync`、`dp_clock_hook` 与 `dp_prewarm_a53` 中途退出） | 消除右半屏短暂横条花屏；但 `dp_clock_hook` 暴露 `dp_ov_release` 栈帧重叠导致 OK 进 SCP 卡死重启 |
| **`v5.7`** | 全量修复 9 个函数 MN10300 栈帧重叠（`dp_ov_restore_locked`/`dp_ov_release` `16→24`、`dp_ov_publish` `32→48`、`dp_ov_text` `24→40`、`dp_ov_render`/`dp_ov_sync`/`dp_split_badge` `24→32`、`dp_read_exact` `24→32`、`dp_stream_file_to_ddr` `40→52`），同步更新全部调用点（静态审计 181 函数 / 235 调用：`0` 重叠 / `0` 不匹配） | E14P 真机全通（OK 进超级菜单、横条花屏消除、`WARM A53` 切画幅即时退出均正常） |
| **`v5.8`** | **双血统纯 Python 化**：新增原厂 OM-1 v1.9（`E143`）支持（`dp_e143.ld` + 32-bit `dp_dma_xfer` + `s2_pool_free` 帧 `32` + `dp_th_dump` 帧 `12`）、原版 `dp_ic_hook`/`dp_sin_hook` 兜底修复、双段重定位 `prebuilt.json`/`prebuilt_e143.json`、`build_diptych_mod.py` 与顶层 `patch_firmware.py`（支持原版 E14P、原版 E143 及衍生改版），并可无缝并入 `om1-color-mod` | `om-emu --sec-ready` + OK→SCP 在原版 E14P 与原版 E143 均通过（E143 `findings: []`、3/3 跨段全门控）；20/20 CPU 单测通过 |

---

## E14P 真机已确认关键地址与钩子

| 符号 / 钩子 | E14P 地址 | 说明 |
| --- | --- | --- |
| `GUI_STATE` | `0x603679e4` | **大端 `(parent << 8) \| child`**（由 `0x610e9afe` 写入）；**Live View = `0x0108`**（非 E143/OM-3 的 `0x0801`！） |
| `CR_GUI` | `0x603679cc` | 指向 GUI 状态类字节的指针（`<5 & !=3` 为拍摄，`5..7` 为回放） |
| `TH_PERMIT` | `0xa32db38c` | Live View TH 许可掩码：`bit0=TFT(ch=2)`，`bit1=EVF(ch=1)` |
| `EYE_WORD` | `0xa32c1f44` | 单字节（`movbu`）：`1`=TFT，`2`=EVF |
| `CR_M44` | `0x62946da0` | `1`=录像模式，`0`=照片模式 |
| `USCLK` | `0x98900284` | 1 MHz 硬件递减计数器 |
| `aget` | `0x603e63fb` | 全局设定读取（`aget(269)` 返回当前画幅值） |
| `s2_dma_copy` | `0x604a2415` | 64-bit DMA：`(4,sp)=src_lo, (8,sp)=src_hi(0), a0=dst_lo, a1=dst_hi(0), d0=len; [d2,a2],64` |
| `s2_pool_free` | `0x6054a21c` | 返回栈帧 **`36`**（E143 为 `32`） |
| `ov_hold` | `0x60207652` | `retf [d2,d3],8`；`CTRL3/CTRL2` 帧更新锁（`d0=ch, d1=0/1`） |
| `hook_dp_img2` | `0x60209455`（8 B） | VSC 提交拦截：Live View 且原厂 `IMG2` 为空时保留状态条/分屏预览/自动回看 |
| `hook_dp_lvl` | `0x602094e9`（5 B） | VSC `IMG2PLANC` 透明度覆写（仅自身活动时设为 `128`） |
| `hook_dp_th` | `0x601e9d88`（8 B） | TH Live View 入口（`dp_th_dump=0x601ee02f`, `dp_th_resume=0x601e9d90`），实现双半屏视口切换 |
| `hook_dp_rv` | `0x60c0b624`（7 B） | RecView 设定读取拦截：拼图照片模式下锁存原开关至 `dp_recview_cfg` 并返回 `0`（OFF），屏蔽单张未拼接回放 |
| `hook_cz1` | `0x60c0439e`（5 B） | 链式拦截 `CapThr_ThroughImage` 画幅查表（`dp_za1` → `cr_za1 0x6034cde4`），`8 → 1` 修复 `getMovableArea` / `startTouchAF` |
| `hook_cz2` | `0x60c02eac`（5 B） | 链式拦截取景放大画幅查表（`dp_za2` → `cr_za2 0x6034cdf5`），`8 → 1` |
| `cr_gar` | `0x60c03559` | 原厂 `CapThr_ThroughImage` 取得当前画幅子程序（帧 `[d2],16`） |
| `frame_site` | `0x61223b05` | 包装为 `dp_gvf`：分屏关闭时 `8 → 9`（居中 `3:4` 框线），分屏开启时 `8 → 1` 隐藏框线 |
| `label_sites`（3 处） | 见 `build_e14p_a53.py` | 包装为 `dp_gvl`：`8 → 1`，配合 `dp_ic_hook` 替换为定制双框图标 |
| `gv_sites`（12 处） | 见 `build_e14p_a53.py` | 包装为 `dp_gv`：`8 → 1`，保障拍摄 GUI 正常处理 `val=8` |
| `gc269_sites`（7+7 处） | 基线 7 + 额外 7 处 AF | 包装为 `dp_gc269`：`CR_A1 == 8` 时直接 `calls (a2)` 并重映射 `8 → 1`，其余模式尾跳 `cr_gc269` |
| `JT 0x60e81f94[8]` | `0x60e81fb4` | 触控缩放跳转表第 8 项补为 `0x60bfd158`（同 `4:3`） |

---

## v5.x 关键排障经验

1. **为什么 v5.4 下触控对焦在 `om-emu` 里看不出异常、真机却完全无响应？**
   - 真机点击屏幕时，`TouchPanelAction_Rec`（`0x6128e7c9 -> 0x6128e809`）调用 `OlyHfwOpeShoot::getMovableArea`（`0x60b06491`）→ `CapThr_ThroughImage::getMovableArea`（`0x60bfd6dd`）→ `0x60c04392` 计算可触控矩形，再用 `0x610e93b7` 裁剪点击坐标。
   - `0x60c0439e`（`hook_cz1`）已被 `om1-color-mod` 的 `cr_za1`（`0x6034cde4`）接管，但 `cr_zm` 只重映射了 `5 → 1` 和 `6/7 → 3`，漏了拼图模式 `8`。`0x60c04392` 只认 `{1,2,3,4,9,10}`，对 `8` 直接跳到 `0x60c044f7` 返回 `NULL`，导致 `getMovableArea` 返回全零矩形并拒绝所有点击（`startTouchAF` 的 `0x60bfc052` 也会遇到 `NULL`）。
   - `om-emu` 的 HLE `getMovableArea` 返回 `0xf0000001`，掩盖了该路径；在 `om-emu` 直接调用 `0x60c04392` 验证后，模式 `8` 从 `0` 变为与 `4:3` 完全一致的 `0xa3701254`（`XPan` 为 `0xa37012f4`）。
2. **`hook_cz1` / `hook_cz2` 寄存器契约与指令长度**
   - 两处均为 **5 字节** `dc rel32` 跳转桩，**严禁**加尾部 `0xcb`。
   - `0x60c04398` 在 `hook_cz1` 之前已装入浮点常量 `d3 = 0x43870000`；`dp_za1`/`dp_za2` 仅使用 `d0, d1, a0` 并以原厂 `[d2],16` 调用 `cr_gar`，严格保持 `d2, d3, a2, a3, sp` 不变。
3. **`dp_gc269` 的 12 字节栈帧安全尾跳**
   - 当 `CR_A1 != 8` 时必须通过 `jmp (a2)` 直接尾跳到 `dp_gc269_next`（`cr_gc269`），不能用普通 `call` 叠加额外栈帧；当 `CR_A1 == 8` 时直接调用 `(12,*a0)`，保留 `d2, d3, a3`。
4. **合成自动回看与原厂相册回放的区别**
   - 拼图模式下 `dp_recview_hook` 临时屏蔽原厂单张 RecView（同时保存用户原始设定 `dp_recview_cfg`），避免第 1/2 张各自弹出未拼接原图并与半屏取景冲突。
   - 第 2 张合成完毕后，A53 同步生成 `768×512` 预览，通过 `dp_review_publish` 直接显示在**实时取景硬件 `IMG2` 叠加层**（持续约 2.5 s 后回到下一组半屏取景），不离开取景状态；若需放大、翻页或删除，按机身 **回放键（▶）** 进相册即可查看已注册进 PlayDB 的全尺寸 `5184×3456` JPEG。
5. **MN10300 `call target,[regs],F` 栈帧重叠陷阱（`v5.7` 根因）**
   - `call target,[d2,d3,a2,a3],F` 将返回地址存于 `(old_sp)`，保存的 `N` 个寄存器位于 `[F - 4*N .. F - 4]`；而函数内任意嵌套 `call` 会覆盖 `(0,sp)`，局部变量通常从 `(4,sp)` 起写。
   - 因此任何含嵌套 `call` 或局部变量的函数必须满足 `F - 4*N >= max_local_end`（有嵌套 `call` 时至少 `>= 4`）。`v5.6` 在 `dp_clock_hook` 中调用原 `F=16` 的 `dp_ov_release` 时，`call UNLOCK` 将返回地址 `0x60f656a9` 覆写进保存的 `a3`，返回 GUI 主循环后在 `0x61280698: mov (a3),d1` 触发 trap reason=3（未对齐数据访问）导致卡死重启。`v5.7` 通过静态审计将全部 9 个重叠函数一次修清。

---

## 自绘 UI 原理：非破坏性硬件 `IMG2` 叠加层（`dp_osd.inc`）

进度条、状态胶囊、右半边哑光灰板、左半边定格预览与合成后自动回看**都不修改原厂菜单控件或 OSD 字体层**，而是直接借用显示控制器 **VSC** 的第二个视频合成图层 **`IMG2`**（`IMG1` 为实时取景画面，`IMG2` 为额外图像叠加层）：

1. **软件绘制 YUV422 像素缓冲**：在 `.dp_ext` 中维护双缓冲 **`256×36` YUV422** 状态条（`512 B` 行距，每帧 `18,432 B`），由 CPU 逐像素写入底色胶囊（`YUV_BG`）、边框（`YUV_BORDER`）、内置点阵文字（`WARM A53`、`HALF 1/2`、`STITCH`、`DONE` 等）及按百分比填充的进度条（轨道 `YUV_TRACK`，状态色为 `YUV_AMBER` / `YUV_CYAN` / `YUV_LIME` / `YUV_EMERALD` / `YUV_RED`）。
2. **1:1 硬件合成**：`dp_ov_publish` 将缓冲地址、尺寸、位置与行距写入当前活动显示通道（TFT `0x9bb90000` 或 EVF `0x9bb88000`）的 VSC 寄存器，打开 `DMAEN` 的 `bit 4`，保持 **1:1 无缩放（`RSZ1=0`）** 输出。
3. **双 Hook 防冲刷**：
   - `hook_dp_img2`：在 Live View 拼图模式下且原厂 `IMG2` 槽位空闲时保留我们的 `IMG2` 层（`d1 |= 0x10`）。
   - `hook_dp_lvl`：仅在确认当前显示的是自有缓冲区时，将 `IMG2PLANC` 透明度覆写为 `128`。
4. **无痕还原与复用**：进菜单、切画幅或切换缓冲前调用 `dp_ov_release` 关掉 `IMG2` 并恢复备份的 13 个原厂寄存器（含 `SPOS` / `AREA3`）。右半灰板、左半 `448×600`（`896 B` stride）定格预览与 `768×512`（`1536 B` stride）自动回看均复用同一套机制。

---

## v5.7 内存布局与发布产物（`out/to-card-a53-v57/`）

- `.dp_boot`：`0x60310b40..0x603110cc`（`1,420 B / 2,640 B`，Section 1，`END1` 不变）
- 菜单表与图标：`0x6070b400..0x6070c5f0`（`4,588 B`，Section 2，`END2` 推进）
- `.dp_ext`：`0x60f42000..0x6102fa00`（`973,312 B / 995,328 B`，Section 6，`END6` 推进）

| SD 卡目标路径 | 大小 | SHA-256 |
| --- | ---: | --- |
| `DCOLYMP/E1439999.BIN` | 240,517,120 B | `e0bebdd38c80b81a9d12c9116acef2e66dd87b0be2dcd8e5f97c697ef2dc8984` |
| `DIPTYCH/DIPTA53.DAT` | 44,581 B | `148ce3f2f6ab6184a01ab1442f9bf5b7da0a28fb56a71922790d3829b120e423` |

---

## `DIPTLOG.TXT` 解码速查

```text
DIPTA53 v5.4 pid=0000000a
D0..10=00000009 ...
...
LOAD_L: 28.5ms DEC_R: 973.0ms ENC_Q94: 451.4ms TOTAL=1453.3ms
PROF_US=<T_RD> <T_RPC> <T_WR> <T_PRE>   (hex microseconds, USCLK = 1 MHz)
```

- `D0=00000009`、`D8=4a504731`（`"JPG1"`）、`D10=00000003`：成功写入 `DCIM/` 并注册 PlayDB
- `D4=00000002`：命中 `DIP2` 快速路径（跳过重读左图）；`00000001` 为 `DIP1` 透明回退
- `D5=00000000`：拍摄期 A53 已预热，零冷启动开销
- `PROF_US`：依次为第 2 张 SD 读取、CPU1 RPC+A53 合成、写卡+PlayDB 注册、第 1 张后台预解码（均为十六进制微秒）

---

## 构建与验证命令

```bash
# 1. WSL 编译 AArch64 引擎并打包 DIPTA53.DAT（仅改 a53dipt64.c 时执行）
wsl -u root --exec bash -c "cd /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych && python3 build_a53dipt.py"

# 2. 构建并校验 E14P 刷卡包（加 --check-only 则不写发布目录）
python a53_diptych/build_e14p_a53.py

# 3. 运行 MN10300 机器码单元测试（19/19）
node a53_diptych/test_dp_a53_cpu.mjs
```

`om-emu` 实时验证须带 `--sec-ready`，确认 `GUI_STATE == 0x0108`、`dp_cz1_next == 0x6034cde4`、`dp_cz2_next == 0x6034cdf5`、`0x60c04392` 模式 `8` 与 `4:3` 一致、OK→SCP 回归（`DP_OV_ON_UC=1`）干净进入 `SS_MENU_LV/ID_ST_MENU_DTL_SCP` 且未新增未门控跨段跳转（基线 6 条）。
