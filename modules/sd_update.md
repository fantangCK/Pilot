# FX30 6.01 SD 增量包

基于 [Himpq/Pilot](https://github.com/Himpq/Pilot) 及贡献者的模块和 SDK，见 [NOTICE](../NOTICE.md)、[LICENSE](../LICENSE) 及各模块许可。仅用于已有配套 FX30 模块的卡，不是完整安装包。

在 WSL ext4 的干净 `fx30-targets` 检出运行 `PILOT_SYSROOT=/path/to/fx30-rootfs bash modules/build-sd-update.sh`。输出在 `local/build/current/sd_update/run_NNN/`。执行 `sha256sum -c SHA256SUMS` 核对展开文件。`fx30_sd_update.zip` 包含五个 SO 和 `templates/layout.json`，不含 `lab/`。模板不自动覆盖个人布局。

1. 关机取卡，备份整份 `pilot/`。确认已有 `pilot_menu_ui.so`、`pilot_sdb.so`、`pilot_canvas.so`、`pilot_grid.so`、`pilot_menu_layout.so`，Menu UI 在首位，Canvas 在 Grid 前，使用内嵌 LCDCal 版本。机型或配置不匹配时停止覆盖。
2. 替换以上五个 SO。旧卡从 `modules.json` 的加载及分组列表移除 `pilot_monitor.so`，将旧 SO 和对应配置移出加载目录。保留其他模块顺序、Wi-Fi、校色和 Grid 预设。`modules/pilot_menu_layout/layout.json` 按[迁移说明](menu_layout/README.md)修改或使用新模板。核对 `pilot.conf` 缓存排除项，更新整卡校验清单，不要用局部摘要替换。
3. 安全弹出，冷启动后检查菜单、SDB 原配置、LCD 校色预览、监看开关和构图预设。异常时关机取卡，恢复整套备份。未改 AP、CP 或常驻 DSO。

## 模块管理与缓存

Pilot 设置 → 模块管理。开关仍是下一次启动选择；`RAM 6ms` 或 `SD 6ms` 是 Core 上次导出的加载来源和总耗时，不是实时状态。旧 Core 没有 `boot-modules.tsv` 时只显示开关。Menu UI、Canvas、Grid 声明允许缓存；是否缓存由 Core 决定，SDB 不加入。不要手动复制到机身。

在 Pilot 仓库根运行 `python -B tools/sd_cache.py pilot_grid.so,pilot_canvas.so --existing /path/to/pilot.conf`，生成只在 `local/build/staging/sd_cache/run_NNN/` 的配置副本。第一个参数是完整排除清单，或 `off`（全禁用）、`default`（删除排除项）。原卡无此文件才用 `--new`。按需核对差异后再手动替换；更新包不会改配置。

## 边界

`lab/pilot_sigma_ui.so` 使用 52 px 行、拖动跟随焦点和只读快照。它需要已验证的前端提供事件和视口，不能仅靠复制启用；原 16 模块清单无空位。开关写入仍由原生 Pilot 菜单处理。照片 LUT 的 CP 目标仍为 A6700；AI WB 依赖缺失的专用移植包，没有验证过的 FX30 目标。两者均不加载。
