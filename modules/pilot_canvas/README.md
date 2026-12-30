# Pilot Canvas & Live Waveform

## FX30 6.01 (`fx30-targets`)

[Himpq/Pilot](https://github.com/Himpq/Pilot) `main` a8a3a76：Canvas 的 `canvas_scope_widget.c`（MIT）提供面板、曲线与配色参考；Grid 使用原版 `pilot_grid_geom.c`；Sigma UI 使用 `sdk/pilot_sigma_ui.h` 和 `sdk/pilot_sigma_playback.h`。Grid、Sigma UI 和本仓 FX30 测光适配代码 沿用 GPL-3.0-only，见 [NOTICE](../../NOTICE.md) 与各目录许可。FX30 不使用 A6700 的地址、输入钩子或屏幕目标。

- FX30 清单使用 MenuUI → Canvas → Grid，配套 Menu Layout。`PILOT_CANVAS_LAB=1 PILOT_GRID_LAB=1 PILOT_MENU_LAYOUT_LAB=1`。Canvas 负责示波、曲线和测光源；LCDCal 仍独立注册选项。升级旧卡见 [SD 更新说明](../sd_update.md)。
- FX30 使用 44×30 OPD 统计而非逐像素视频。暗色卡片、刻度、双层填充、两次平滑与高亮轮廓适配 170×94 面板。填充与轮廓共用逐列 Q8 高度，边缘按覆盖率分配透明度。共享提交仍限 494 个矩形；槽 0 的 Sprite 预留 2784 个矩形（每列两段填充和至多三段边缘，加标题刻度），槽 1 不变。扩容后需真机验证分配、刷新负载及 LCD 重绑。直方图横轴是信号值，纵轴是相对频数。默认尺寸下轮廓为 1 像素，陡坡用单列连接。测光与图层直接调用，不再查找外部示波模块。
- 监看工具 → 示波抗锯齿：四种图表共用，当前会话默认开，关闭后按整像素绘制，不改变曲线、数据来源或填充对齐。
- Grid 沿用 G1 预设编号，追加三分、三分加对角、十字；1:1、2.39:1、2.35:1 仍在画幅设置里。Sigma UI 仅为可选测试模块，依赖验证过的输入/显示会话；模块列表只读，不写清单。勿直接用测试包覆盖整卡。

## ILCE-6700

为 ILCE-6700（固件 2.00）提供 Live View 原生画布绘制引擎与实时波形图/示波器悬浮组件，模块文件为 `pilot_canvas.so`。

<table>
  <tr>
    <td width="33%"><img width="100%" alt="LUMA 波形图" src="assets/waveform_luma.png" /></td>
    <td width="33%"><img width="100%" alt="RGBW 波形图" src="assets/waveform_rgbw.png" /></td>
    <td width="33%"><img width="100%" alt="对焦与状态组件" src="assets/focal_widget.png" /></td>
  </tr>
  <tr>
    <td colspan="3" align="center"><img height="300" alt="对焦距离读数（快门半按，右上角 ~0.40m）" src="assets/focus_distance.png" /></td>
  </tr>
</table>

## 功能

- **实时波形图与直方图**：直接读取 CP RAM 12-bit 线性 OPD 测光网格与实时白平衡增益，在取景器（LCD / EVF）中以 10 Hz 渲染 5 种视图：
  - **RGB Parade**：R / G / B 三通道并排波形
  - **White Wave (LUMA)**：亮度波形与高亮峰值包络
  - **RGB Wave (RGBW)**：R / G / B 叠加波形
  - **RGB Hist**：0–100 IRE 三色叠加直方图
  - **Off**：隐藏示波器
- **对焦距离读数（快门半按触发）**：钩住 appFw 的 `osal_rcv_msg_tmo` 观察输入队列里的快门半按消息（键 `0x01F1`），半按期间读取 CP 的镜头距离字段（`0x01602BBC` / 有效位 `0x01602C30`，回退到 `0x016A4AB0`）并在取景器右上角显示 `~1.23m` / `<0.01m` / `∞`，松开半按即隐藏；固件不是 2.00 时自动跳过。
- **色彩与校准**：支持 **Rec.709** / **S-Log3** 伽马曲线切换与 **WB Calib**（实时白平衡增益校准），顶栏同步显示当前曲线与镜头焦距。
- **触摸与按键交互**：
  - 点击面板循环切换波形模式；
  - 长按拖拽自由调整面板位置，自动保存至 `/pilot/modules/pilot_canvas/layout.cfg`；
  - 按相机 `DISP` 键可在“无信息”页面后切入/切出 Pilot 虚拟显示页。
- **通用绘图与多文本服务（供其他模块调用）**：通过 [`pilot_canvas.h`](pilot_canvas.h) 导出基于原生 `ux::gfxeng::Sprite` 的批量矩形、折线、网格、5×7 OSD 字体绘制接口，以及互不覆盖的多槽位 `MultiLineTextSprite` 文本接口（`pilot_canvas_text_set`）。

> **说明**：伪色（False Color）目前为实验性功能，尚在验证中，暂未在本版本作为稳定特性启用。

## 依赖

- [Pilot v0.2.0](https://github.com/Himpq/Pilot/releases/tag/v0.2.0)（A6700）
- [MenuUI v0.3.0](https://github.com/Himpq/Pilot/releases/tag/menu-ui-v0.3.0)（需排在 `pilot_canvas.so` 之前加载，用于提供 Live View 宿主挂接与 Pilot 菜单设置项）

## 安装

1. 将 `pilot_canvas.so` 复制到 SD 卡 `/pilot/`。
2. 在 `/pilot/modules.json` 中启用 `pilot_menu_ui.so` 与 `pilot_canvas.so`（`pilot_menu_ui.so` 需排在前面，可参考 [`modules.example.json`](modules.example.json)）。
3. 装卡并完整断电重启相机。

## 使用

1. 在 Live View 界面按 `DISP` 切到波形图页面，或点击/拖拽面板直接切换模式与调整位置。
2. 打开 **设置 → 操作自定义 → Pilot → pilot_canvas.so**，可配置：
   - **Scope Mode**：`RGB Parade` / `White Wave` / `RGB Wave` / `RGB Hist` / `Off`
   - **Gamma Curve**：`Rec.709` / `S-Log3`
   - **WB Calib**：`Off` / `Auto`
   - **Focus Distance**：`Off` / `On`（默认关闭；开启后仅在半按快门时显示）
3. 模块日志位于 `/pilot/modules/pilot_canvas/module.log`（或 `/pilot/log.txt`）。

## 停用

在 Pilot 菜单中将 **Scope Mode** 设为 `Off`，或从 `/pilot/modules.json` 中移除 `pilot_canvas.so` 后完整断电重启。
