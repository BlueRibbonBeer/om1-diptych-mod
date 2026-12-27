# OM-1 II Ported (`E14P`) Half-Frame Diptych Mod — A53 + PlayDB/DCF Edition (`v4.0` 真机已验证)

本目录是当前活跃的主路线实现，彻底取代历史 `route1/` 方案（“2.6 KB 夹缝 + 软编预览 + `D66T.BIN` + 多重曝光触发”）。基于 `om1-color-mod` 的 E14P FS1 5p-crop 基线构建，实现**两次普通快门自动合成真全尺寸 `5184×3456` Q94 双联画**、**模式预热**与**非破坏性硬件 `IMG2` 状态/进度条**。

> **基线要求**：`om1-color-mod/out-fs1/E1431900-fs1-ccwheel-5p-crop.BIN`（E14P，SHA-256 `688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81`）。仅限匹配的 E14P 实验机，切勿刷入原厂 E143 v1.9 或其他机型。

---

## 版本演进与真机实测结果

| 版本 | 核心改进 | 真机实测（OM-1 E14P） |
| --- | --- | --- |
| `v1` | 双核 A53 64-bit 引擎 + PlayDB/DCF 增量注册 + 64-bit DMA | 首通成片（`P2090098/0101`）；A53 耗时 `5,688.2 ms`（`DEC=5,146.6 ms`, `ENC=540.0 ms`） |
| `v2` | NEON 13-bit 定点 IDCT + 智能横竖屏自适应裁切/旋转 + 中心 `3:4` 取景框线（`dp_gvf: 8→9`）+ `val=8` 升级满画幅 `4:3`（`5184×3888`） | A53 降至 `2,355.1 ms`（`DEC=1,922.4 ms`, `ENC=431.0 ms`）；框线与构图真机确认正常 |
| `v3` | `DRI=4` SWAR 扫标 + 2 核分段单图解码 + 零解码裁边跳过 + 第 1 张后台预解码（`DIPP → DIP2`）+ `cvac_ok` 缓存 | A53 降至 **`1,281.2 ms`**（`LOAD_L=27.3 ms`, `DEC_R=790.0 ms`, `ENC_Q94=463.6 ms`） |
| `v3.1` | Direct-DMA `OS_FOPEN("rd")` + 512 KiB 非缓存零 `FLUSH` 传输 + `USCLK`（`0x98900284`）微秒级分段打点（`PROF_US`） | 第 2 张 SD 读取 **`192.8 ms`（`51.8 MB/s`，提速 ~18×）**，热机第 2 张总耗时 **`1.78 秒`**（仅开机第 1 组受冷启动影响） |
| **`v4.0`** | **进入 `Diptych 3:4` 自动 `--warm` 预热 A53（零 DDR 池）+ 非破坏性 `IMG2` YUV422 状态胶囊与进度条 + 连拍 `N-1 → N` 补漏 + E14P 大端 `GUI_STATE=0x0108` 修正** | **真机已验证（`P2090126..P2090131`）**：开机第 1 组与第 2 组均仅 **~2 秒壁钟出图**（`T_PRE=1,003.4 ms`, `T_RD=219.4 ms`, `T_RPC=1,472.4 ms`, `T_WR=130.1 ms`，第 2 张端到端 **`1.82 秒`**），进度条首刷正常显示 |

---

## E14P 真机已确认关键地址与硬件差异

| 符号 / 钩子 | E14P 地址 | 说明 |
| --- | --- | --- |
| `GUI_STATE` | `0x603679e4` | **大端 `(parent << 8) \| child`**（由 `0x610e9afe` 写入）；**Live View = `0x0108`**（非 E143/OM-3 的 `0x0801`！） |
| `EYE_WORD` | `0xa32c1f44` | 单字节（`movbu`）：`1`=TFT，`2`=EVF |
| `CR_M44` | `0x62946da0` | `1`=录像模式，`0`=照片模式 |
| `USCLK` | `0x98900284` | 1 MHz 硬件递减计数器 |
| `aget` | `0x603e63fb` | 全局设定读取（`aget(269)` 返回当前画幅值） |
| `s2_dma_copy` | `0x604a2415` | 64-bit DMA：`(4,sp)=src_lo, (8,sp)=src_hi(0), a0=dst_lo, a1=dst_hi(0), d0=len; [d2,a2],64` |
| `s2_pool_free` | `0x6054a21c` | 返回栈帧 **`36`**（E143 为 `32`） |
| `ov_hold` | `0x60207652` | `retf [d2,d3],8`；`CTRL3/CTRL2` 帧更新锁（`d0=ch, d1=0/1`） |
| `hook_dp_img2` | `0x60209455`（8 B） | VSC 提交拦截：Live View 且原厂 `IMG2` 为空时保留状态条/分屏预览 |
| `hook_dp_lvl` | `0x602094e9`（5 B） | VSC `IMG2PLANC` 透明度覆写（仅自身活动时设为 `128`） |
| `hook_dp_th`（v5 调研已确认） | `0x601e9d88`（8 B） | TH Live View 入口（`dp_th_dump=0x601ee02f`, `dp_th_resume=0x601e9d90`，几何编程 `0x6020336f`） |
| `frame_site` | `0x61223b05` | 包装为 `dp_gvf`，`val=8` 映射为 `9`（原生居中 `3:4` 框线）；`5/6/7` 零帧尾跳 `cr_gvf` |

---

## v4.0 内存布局与发布产物（`out/to-card-a53-v4/`）

- `.dp_boot`：`0x60310b40..0x60310ecc`（`908 B / 2,640 B`，Section 1，`END1` 不变）
- 菜单表与图标：`0x6070b400..0x6070c890`（`5,260 B`，Section 2，`END2` 推进）
- `.dp_ext`：`0x60f42000..0x60fcee00`（`577,024 B / 974,848 B`，Section 6，`END6` 推进，剩余 ~398 KiB）

| SD 卡目标路径 | 大小 | SHA-256 |
| --- | ---: | --- |
| `DCOLYMP/E1439999.BIN` | 240,517,120 B | `153b50e356a6107a32ee0f391524911ebf893c7dc46ac5c507b9e1d4baff16ee` |
| `DIPTYCH/DIPTA53.DAT` | 42,345 B | `d6d0a26b8a3c7a1ae63cff04cee1192c61835c9107bf14ca5709ee96ad2fa971` |

---

## `DIPTLOG.TXT` 解码速查

```text
DIPTA53 v4.0 pid=0000000a
D0..10=00000009 c0ac9c00 007e535c 00a079e4 00000002 00000000 00000000 00000001 4a504731 0026db8c 00000003
...
PROF_US=<T_RD> <T_RPC> <T_WR> <T_PRE>   (hex microseconds, USCLK = 1 MHz)
```

- `D0=00000009`、`D8=4a504731`（`"JPG1"`）、`D10=00000003`：成功写入 `DCIM/` 并注册 PlayDB
- `D4=00000002`：命中 `DIP2` 快速路径（跳过重读左图）；`00000001` 为 `DIP1` 透明回退
- `D5=00000000`：拍摄期 A53 已预热，零冷启动开销
- `PROF_US`：依次为第 2 张 SD 读取、CPU1 RPC+A53 合成、写卡+PlayDB 注册、第 1 张后台预解码（均为十六进制微秒）

---

## 构建与验证命令

```bash
# 1. WSL 编译 AArch64 引擎并打包 DIPTA53.DAT
wsl -u root --exec bash -c "cd /mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/a53_diptych && python3 build_a53dipt.py"

# 2. 构建并校验 E14P 刷卡包（加 --check-only 则不写发布目录）
python a53_diptych/build_e14p_a53.py

# 3. 运行 MN10300 机器码单元测试（12/12）
node a53_diptych/test_dp_a53_cpu.mjs
```
