# FX30 6.01 SD 增量包

基于 [Himpq/Pilot](https://github.com/Himpq/Pilot) 及贡献者的模块和 SDK，见 [NOTICE](../NOTICE.md)、[LICENSE](../LICENSE) 及各模块许可。仅用于已有配套 FX30 模块的卡，不是完整安装包。

在 WSL ext4 的干净 `fx30-targets` 检出运行 `PILOT_SYSROOT=/path/to/fx30-rootfs bash modules/build-sd-update.sh`。输出在 `local/build/current/sd_update/run_NNN/`。执行 `sha256sum -c SHA256SUMS` 核对展开文件。`fx30_sd_update.zip` 仅含以下五个文件，`lab/` 不入包。

1. 相机关机后取卡。先备份整份 `pilot/`，确认原卡 `modules.json` 中有同名 `pilot_menu_ui.so`、`pilot_sdb.so`、`pilot_canvas.so`、`pilot_monitor.so`、`pilot_grid.so`；Menu UI 在首位，Canvas 先于 Monitor 和 Grid，使用内嵌 LCDCal 版本。若名称、机型、载入顺序或配置不符，停止覆盖。
2. 只替换这五个同名文件，不删除原目录。保留 `modules.json`、`pilot.conf`、`modules/pilot_sdb/wifi.conf`、布局、校色和 Grid 预设。不要混装另一个 `pilot_sdb_fx30.so`。原卡的文件摘要清单需另行更新，不用这份局部清单替换它。
3. 安全弹出，冷启动后检查菜单、SDB 原配置、LCD 校色预览、监看开关和构图预设。异常时关机取卡，恢复整套备份。未改 AP、CP 或常驻 DSO。

## 模块管理与缓存

Pilot 设置 → 模块管理。开关仍是下一次启动选择；`RAM 6ms` 或 `SD 6ms` 是 Core 上次导出的加载来源和总耗时，不是实时状态。旧 Core 没有 `boot-modules.tsv` 时只显示开关。Menu UI、Canvas、Monitor、Grid 声明允许缓存；是否缓存由 Core 决定，SDB 不加入。不要手动复制到机身。

在 Pilot 仓库根运行 `python -B tools/sd_cache.py pilot_grid.so,pilot_monitor.so --existing /path/to/pilot.conf`，生成只在 `local/build/staging/sd_cache/run_NNN/` 的配置副本。第一个参数是完整排除清单，或 `off`（全禁用）、`default`（删除排除项）。原卡无此文件才用 `--new`。按需核对差异后再手动替换；更新包不会改配置。

## 边界

`lab/pilot_sigma_ui.so` 使用 52 px 行、拖动跟随焦点和只读快照。它需要已验证的前端提供事件和视口，不能仅靠复制启用；原 16 模块清单无空位。开关写入仍由原生 Pilot 菜单处理。照片 LUT 的 CP 目标仍为 A6700；AI WB 依赖缺失的专用移植包，没有验证过的 FX30 目标。两者均不加载。
