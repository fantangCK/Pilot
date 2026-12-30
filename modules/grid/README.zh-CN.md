# Pilot：构图网格（`pilot_grid.so`）

[English](README.md) · 中文

### Fork 多机型构建

基于 [Himpq/Pilot](https://github.com/Himpq/Pilot) `a8a3a76`。三机型共享官方 `pilot_grid_geom.c` 和图层管理。`PILOT_MODEL=a6700` 或 `a7c2` 默认保留官方菜单和 `config.txt`，加 `PILOT_GRID_PROFILES=1` 可试用 G1 菜单。`fx30` 固定使用 G1，保留 `grid.bin`、双框、旋转、遮幅、螺旋线和视口重绑。两种配置互不覆盖。标准白色三分线、黄金分割和十字使用官方带暗边的画法；FX30 对角线按矩形预算降采样。

指定对应机型的 `PILOT_SYSROOT`，例如 `PILOT_MODEL=a7c2 PILOT_SYSROOT=/path/to/a7c2 bash modules/grid/build.sh /path/to/output/pilot_grid.so`。每个机型单独构建，依赖匹配的 MenuUI 和 Shared Canvas。A7C2 及扩展版未实机验证，以下实机记录只针对上游原版。

适用机身：**Sony ILCE-6700（固件 2.00）**

状态：**主机测试通过（109 项检查全绿）· 交叉编译 `-Werror` 零警告、发布校验通过 · 实机验证通过（ILCE-6700 固件 2.00）**

a6700 原厂只有一种构图辅助：三分线。本模块把其他机身和其他厂商提供的
构图参考补齐，全部以 `pilot_canvas` 叠加层的形式画在 Live View 上：

| 网格 | 显示内容 |
|---|---|
| 关闭 | 什么都不画 —— 释放 layer，而不是画一帧空白 |
| 三分线 | 经典三分线 |
| 黄金分割 | 0.382 / 0.618 黄金分割线 |
| 三分线+对角 | 三分线 + 两条对角线 |
| 1:1 方形 | 在 3:2 取景里居中标出方形画幅 |
| 2.39:1 电影 | 宽银幕遮幅带 |
| 2.35:1 电影 | CinemaScope 遮幅带 |
| 中心十字 | 仅中心十字，线宽 2 px，亮天空下也看得清 |

另有一个独立的 **网格不透明度** 选项：25 / 50 / 75 / 100 %。

## 安全性

- **不写任何补丁。** 没有 RAM 补丁、不调用 `mprotect`、不写 `appFw.so`、
  `/cp/`、WBI、`/setting/` 或任何 flash 位置。模块的全部效果就是它交给
  `pilot_canvas` 的那些像素。
- **拔电池无残留。** 因为从不触碰 RAM 以外的东西，拔电池不会留下任何痕迹，
  网格随进程一起消失。
- **出厂即关闭。** 没有 `config.txt`、或网格设为「关闭」时**完全不占 layer**，
  在你选定网格之前模块是彻底惰性的。
- **绝不抢 SigmaUI 的 layer。** `pilot_canvas` 一共只提供 2 个共享纹理
  layer，SigmaUI 打开菜单时会占其中一个。本模块在 `grid_render()` 内部
  **懒申请** layer（不在模块初始化时申请），并且一旦把网格关掉就立刻归还
  —— 所以「装了但关着」的模块对 SigmaUI 零成本。如果两个 layer 恰好都被
  占，模块报告「不可用」并在下一次菜单变更时重试，**不会去抢**。
- **没有 `pilot_canvas.so` 时惰性。** 所有 canvas 符号都在调用时用 `dlsym`
  解析，且**失败结果不缓存** —— 加载顺序由用户决定，layer API 可能稍后才
  出现。提供方缺失时菜单描述显示「需要 pilot_canvas.so 0.5.0 及以上」，
  并弹一条横幅说明屏幕为什么没变。

## 依赖

`pilot_menu_ui.so`（菜单入口）和 `pilot_canvas.so`（绘制表面）。在
`/pilot/modules.json` 里把它们排在 `pilot_grid.so` **前面**：

```json
{
  "modules": {
    "pilot_menu_ui.so": true,
    "pilot_canvas.so": true,
    "pilot_grid.so": true
  }
}
```

## 绘制方式

叠加层坐标系由 `pilot_canvas` 固定为 640×480（`CANVAS_SCREEN_W/H`、
`TEX_OVERLAY_MAX_W/H`），由索尼自己缩放到实际显示器，所以 LCD 与 EVF 保持
一致，不需要分输出开关。

帧格式是 `0xRGBA4444`，打包方式与 `sigma_argb_to_rgba4444()` 完全一致 ——
alpha 为 0 时整个像素写 0，因此透明区域对合成器零开销。每条线是「白色实芯
+ 1 px 深色描边」：白线在亮天空下会消失，黑线在夜景下会消失，描边是为了
让它在两种场景都读得出来。**所有描边先写、实芯后写**，所以一条线的深色
描边不会盖住相邻线的白芯。

## 文件结构

| 文件 | 职责 |
|---|---|
| `pilot_grid_geom.c/.h` | 网格几何 + RGBA4444 光栅化。零 SDK 依赖，整个文件都能链进主机测试。 |
| `pilot_grid.c/.h` | `pilot_canvas` 共享 layer 的接线：懒申请 / 绘制 / 清空 / 归还。 |
| `pilot_grid_main.c` | 模块入口、MenuUI 注册、配置持久化。**无 worker 线程**。 |
| `localization.h` | 中英文字符串。`toast_*` 在**两种语言下都是纯 ASCII**，原因见下。 |
| `tests/test_grid.c` | 主机单元测试，直接链真实几何实现（不是模型）。 |

### 为什么提示文字两种语言都是 ASCII

`toast_unavailable` 走的是 MenuUI banner，而 banner 用的是索尼原厂录制时间
字体（RID `0x0207A018`）。该字体只有数字和拉丁字形，任何 CJK 字符都会渲染
成豆腐块。菜单标签和 `desc_*` 之所以可以放心翻译，是因为那些由 SigmaUI
用它自己预光栅化的雅黑字形来画。

## 构建

```bash
bash build.sh                 # 原生交叉工具链
bash ../../toolchain/build_module.sh grid pilot_grid.so \
     pilot_grid_geom.c pilot_grid.c pilot_grid_main.c   # zig cc 包装器
```

主机测试（不需要相机）：

```bash
cc -std=c11 -O1 -Wall -Wextra -o test_grid tests/test_grid.c && ./test_grid
# 109 passed, 0 failed
```

## 实机验证

在 ILCE-6700（固件 2.00）上跑过：**8 种网格 + 4 档不透明度全部逐一点过，
13 次 `GRID_APPLY` 全部 `ok=1`**，含一次 `mode=off` 正确归还 layer（`layer=0`）。
配置跨重启保持：`GRID_MENU_READY mode=diagonal alpha=1 provider=1 model=a6700`
→ `GRID_APPLY trigger=boot mode=diagonal alpha=1 ok=1 layer=1`。

代表性日志（一次完整遍历）：

```
GRID_APPLY trigger=menu mode=golden       alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=diagonal     alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=square_1_1   alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=cinema_2_39  alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=cinema_2_35  alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=center_cross alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=off          alpha=2 ok=1 layer=0   ← layer 已归还
GRID_APPLY trigger=menu mode=diagonal     alpha=0 ok=1 layer=1
GRID_APPLY trigger=menu mode=diagonal     alpha=1 ok=1 layer=1
GRID_APPLY trigger=menu mode=diagonal     alpha=2 ok=1 layer=1
GRID_APPLY trigger=menu mode=diagonal     alpha=3 ok=1 layer=1
```

## 已知限制

- 网格在 640×480 上绘制后被拉伸到显示器，所以一条细线并不严格等于 1 个
  LCD 像素宽。
- 1:1 与遮幅类网格标出的是**当前取景里的一个画框**，不会改变录制宽高比
  —— 要改录制画幅请用 `video_modes`。
