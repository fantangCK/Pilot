# FX30 6.01 USB SSD：CP/AP 边界复核

更新时间：2026-12-30

## 结论

本轮复核 `pilot/local/analysis/cp/fx30_601/symbols.sqlite3` 后，**没有找到 CP 侧 Type-C、VBUS、USB Host、MSC 或 `/dev/usb/buspwr` 的控制实现**。CP 侧负责成像/录像状态机和录制门控；USB-C 角色、VBUS、DWC3、Host/MSC、挂载与分区枚举属于 AP/原厂 USB 栈。

因此 Pilot 的下一步不应向 CP 写入猜测地址，也不应通过 CP 伪造“已供电/已识别”。应先在 AP 侧复原原厂 USB-LAN 的完整事务，然后把 CP 仅作为录制可用性和停止状态的只读门控。

## CP 侧已确认的录制边界

符号数据库中的可复核入口：

- `JudgeRecStart`：VA `0x001a269c`，存在 `Not Recordable Time`、`Not Imaging or ADF Ready` 等拒绝路径；调用点见 `0x001c03a6`。
- `SetDataStorage`：VA `0x0039aa88`，属于 CP 数据存储设置，不是 USB Host/Type-C 角色切换入口；没有可靠调用者记录。
- 录像请求/完成字符串集中在 `MSG_ID_INFRABB_VIDEO_REQUEST_REC_START/STOP`、`MSG_ID_INFRABB_VIDEO_TRIGGER_REC_START/STOP` 和 ADF/PinMgr 状态；这些是 CP 录像时序，不是外部 USB 供电 API。
- CP 中出现的 `HOST` 字符串是 DSP1↔HOST 调试帧标签；没有证据表明它是 USB Host 控制器。
- CP 字符串中没有可归属的 `usb_buspwr`、`USB_HOST`、`VBUS`、`MSC`、`usb-storage`、`libUsbControl` 或 Type-C 角色命令。

## AP 侧应继续追的原厂链路

已冻结的 AP 证据显示原厂 USB-LAN 至少包含以下层次，不能只写 PM：

1. `libBusPower` / `libUsbBusPower`：通过 `/dev/usb/buspwr` 的 `SetPortRole` 变更端口参数；返回值不是协商成功回执。
2. `libUsbControl`：`actionIfStartHost` → `UsbIfWrapper::StartHost(0)`，带资源掩码、同步完成消息和停止路径。
3. `libInfraUsbCmn`：Host DID、`createHost`/`start_host`，写 DWC3 `power/control=on`，并通过接口注册链路启动 Host。
4. `libInfraUsbHostStorage`：`usbhmscif_init`、HostStorage 初始化和 USB MSC 回调注册。
5. `libNetServiceEther`：原厂 USB-LAN 菜单编排 Host/网络/端口资源，不能把网络连接失败当成 Host 失败。

## 对当前 Pilot 的影响

当前 v0.8.1 的 `PM A/A; role unchanged` 只证明父控制器和 DWC3 runtime-PM 事务可恢复。照片中的：

```text
Gadget / No USB disk
PORT1=0
Root0 Dev0 MSC0
No port lease
```

与 CP 无关，直接说明 AP 还没有完成 Source/Host/MSC 会话。

下一版实现必须按以下顺序增加 AP 侧受控会话，并在每一步有读回证据：

```text
CP/AP idle gate
→ AP 端口策略/BusPower 申请
→ 读回 Source/DFP 与 VBUS
→ UsbControl StartHost 事务
→ HostStorage/MSC 设备出现
→ 分区/文件系统只读探测
→ 仅在稳定窗口后开放外录
```

任何一步失败都要反向释放并恢复原值；不修改 CP RAM，不调用未验证私有 ioctl，不以 `PM A/A` 或单一 `power=2` 代替 Source/Host/MSC 回执。
