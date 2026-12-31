# InfraMediaDetect 层取证 — 逻辑断开/重连卡

目标：不拔卡，让原厂栈认为槽 1/槽 2 无卡（UI 空槽），再一键恢复。
模式无关——detect 层在电影管线之下，"无卡"后走的路径与物理拔卡完全相同
（空闲=直接卸载；录像中=介质错误中止→回 STBY→卸载）。

固件：FX30 6.01，`usr/lib/libInfraMediaDetect.so`
SHA256 前缀 `4c1dbb30`（见 hotplug-evidence.md）。
反汇编工具：`aarch64-linux-gnu-objdump`（host objdump 不认 aarch64）。

## 1. 存在性判定链（已确认）

```
kernel mmc_drv 卡检测 IRQ
  → MWF 事件 → InfraMediaDetectThreadBase::ParseMessage (0xcc74)
  → DispatchFunction (0xc848) 表驱动分派（事件字 &0xffff + 子参数匹配，
    跳转表在 .rodata，条目 0x20B，handler 尾调用 br x3）
  → 处理器投递内部消息 0x80000005 / 0x80000006
  → InfraMediaDetectThreadRM::ParseInternalMessage (0x1091c)
      写 RMDATA[i] 存在性字节 → 立即调用 Update() (0xfb48)
  → Update() 状态机 → 无卡 → mcmn_drv_reject → 卸载 → UI 空槽
```

## 2. RMDATA 结构（线程对象 this 内嵌）

`RMDATAInfo rmdata[3]` @ `this+0x258`，stride 24B。
Update 真正读取的存在性三元组（ParseInternalMessage 写入点已核实）：

| 偏移 | 含义（由 Update 扫描逻辑反推） |
|---|---|
| rmdata[i]+0x10 (this+0x268+i*24) | detect 线激活标志，须 !=0 才参与扫描 |
| rmdata[i]+0x11 (this+0x269+i*24) | 细分标志（!=0 时 rm_idx 有效，否则=3 无卡） |
| rmdata[i]+0x12 (this+0x26a+i*24) | 介质就绪标志，须 !=0 才算"有卡" |
| rmdata[i]+0x13 (this+0x26b+i*24) | 高 4bit 状态/nibble |

Update() 扫描规则（0xfb90–0xfc24）：对每个 MediaInfo 槽（this+0x110 起，
stride 0x70，共 3 个），按 `this+0x11c+i*0x70` 的 RM 位掩码遍历 RM 0..2：
位设置 + rmdata[i]+0x10!=0 + rmdata[i]+0x12!=0 → 命中 w0=i；
全部落空 → w0=3 = "无可用卡" → 状态机驱动 reject/卸载。

## 3. 两个内部消息（ParseInternalMessage 0x1091c 分派）

### 0x80000005 — 卡状态广播（param 0x1005，struct≥7B，首字节==2）

payload[3..6] 为 4 字节 detect 位域，逐位拆包写入全部 3 个 RMDATA：

```
p[3].b0 → RM0.+0x10    p[4].b0 → RM0.+0x11    p[4].b1 → RM0.+0x12    p[4].b4-7 → RM0.+0x13
p[3].b1 → RM1.+0x10    p[5].b0 → RM1.+0x11    p[5].b1 → RM1.+0x12    p[5].b4-7 → RM1.+0x13
p[3].b2 → RM2.+0x10    p[6].b0 → RM2.+0x11    p[6].b1 → RM2.+0x12    p[6].b4-7 → RM2.+0x13
```

处理完立即 `Update()`（0x10d38）。写入点：0x10cb8–0x10d30。

### 0x80000006 — 单 RM 覆盖（params 0x1007=rm_idx≤2, 0x1008=value）

0x10d68 起：备份 rmdata[rm_idx]+0x10 字到 +0x0c 备份槽，然后
`+0x10=1, +0x11=0, +0x12=(value!=0)`，随后走后续处理。
→ value=0 产生"detect 激活但无介质"态；value!=0 产生"完全在位"态。
这是现成的按槽覆盖接口，若能投递内部消息即可免结构手术。

## 4. RM 索引映射（与 usbssd_proxy 一致）

- RM0 = ?（未用/内部）
- RM1 = 槽 2（USB SSD 代理目标，`USBP_RMIDX_SLOT2=1`）
- RM2 = 槽 1（Pilot 系统卡，`USBP_RMIDX_SLOT1=2`）

## 5. Update() 状态机要点（0xfb48–0xfd48）

MediaInfo 槽状态字 `[this+0x140+i*0x70]`：
- 0→1：扫描命中卡，记录 rm_idx（this+0x13c+i*0x70）
- 1：卡消失（w0=3）→ `mcmn_drv_reject(this+slot,1)` → 状态=2
- 2：卡回归 → `NotifyInOutEventByMediaInfo` → 回 1
- 2+仍无卡 → 仅 RecordRmEat 日志（稳态）

reject 后还有 `[this+0x128+i*0x70]` 字节、计数器 `[+0x13a]` 等滞后字段，
重连时由后续 Update 自然收敛，预计无需手工复位（待真机验证）。

## 6. 线程对象定位方案（待实现）

- `InfraMediaDetectThreadRM` 有 vtable（`_ZTV24InfraMediaDetectThreadRM`，
  .data.rel.ro，导出与否待查 dynsym）。
- detect 线程与 MediaCommon 同进程（AP 侧 im.elf 系），pilot 模块同进程
  → 模块内 `dlopen libInfraMediaDetect.so` 取基址 → vtable 地址 →
  扫 `/proc/self/maps` 可写段找 `*p == vtable+16` 的对象指针。
- 验证：对象 +0x268 处应见 RMDATA 三元组合理值；+0x11c 掩码位。

## 7. 逻辑断开/重连设计（定稿方向）

**断开(slot)**：定位 this → 保存 rmdata[rm].b(+0x10..0x13) →
清 +0x10/+0x12（或走 0x80000006 等价语义）→ 直接调
`dlsym(Update)(this)` → reject→卸载→UI 空槽。

**重连(slot)**：恢复保存的字节 → 调 Update() → 命中→挂载→UI 恢复。

**未决风险**：
- RMDATA 是否被 0x80000005 周期性重发覆盖——若是，需 worker 周期
  压制（usbssd_session 已有 200ms 循环模式可复用）。静态看 0x80000005
  由卡检测事件驱动，周期性未知，真机一次即可判明。
- Suspend/Resume（0xfe84/0xff94）会清零 RMDATA 区（0xffd4–0x10004）
  → 睡眠唤醒后 detect 重学真实状态，压制自动失效——需在唤醒后重断。
- 槽 1=RM2 是 Pilot 系统卡：逻辑断开可能影响 SDB/模块通道，风险高于
  槽 2，建议先只做槽 2（SSD）验证。
- Update 仅由内部消息触发——手工调 Update 或投递内部消息均可，
  直接调符号最省。

## 8. 取证命令备忘

```bash
cd local/firmware/device/fx30_601/files/usr/lib
aarch64-linux-gnu-objdump -d libInfraMediaDetect.so --start-address=0xXXXX --stop-address=0xYYYY
# Update=0xfb48 ParseInternalMessage=0x1091c CallbackPointFromMcmn=0xf07c
# DispatchFunction=0xc848 Main=0xcfb4 NotifyInOutEventByMediaInfo=0xf8d8
# SetRMDATAHold=0x10504 StopInOut=0x106a4 Suspend=0xfe84 Resume=0xff94
```
