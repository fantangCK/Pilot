# FX30 6.01｜MediaCommon 媒体代理移植对照（A7M4 → FX30）

2026-12-29，离线静态核对。样本 `qemu/output/dbg15/lib/libInfraMediaCommon.so`，SHA-256
`1ddec7e4d903eaca7cdc7901936b99a9bf97bc52f67259cd3ebb3ee60620b40b`（与 mcmn-evidence.md 同一样本）。
参考实现 `reference/sony-a7m4-custom-firmware/native/usb-ssd-recording/media_common_hook.c`（A7M4 6.02）。
下列地址均为各 ELF 的十六进制 VA。结构偏移十进制。**未运行样本、未接触设备；布局对应是静态推断，装机前必须运行时复核。**

## 1. 符号对应：A7M4 全部 hook 目标在 FX30 均有同名导出

FX30 的 libInfraMediaCommon **未剥离符号**。A7M4 hook 依赖的每个符号均存在：

| 符号 | A7M4 VA | FX30 VA |
|---|---|---|
| mcmn_drv_rm_mount | 3be50 | 3be00 |
| mcmn_drv_rm_open | 3ba78 | 3ba2c |
| mcmn_drv_rm_reject | 3bd10 | 3bcc4 |
| mcmn_drv_default_updatepginfo_write | 239c0 | 23624 |
| mcmn_drv_default_readv | — | 224b8 |
| mcmn_drv_default_writev | — | 23980 |
| mcmn_drv_default_flush | — | 23568 |
| mcmn_drv_default_release | — | 233e0 |
| mcmn_drv_default_getsizero | — | 253b4 |
| mcmn_drv_default_pg_ctl | — | 23dcc |
| mcmn_drv_default_setpgtype | — | 2511c |
| mcmn_drv_default_updatestatus | — | 2342c |
| mcmn_drv_default_areadv / awritev / aflush | — | 2299c / 23d08 / 22ef4 |
| mcmn_drv_default_setup_async / cleanup_async | — | 24c5c / （导出表另有） |
| mcmn_drv_default_discard_impl | — | 24bb4 |
| mcmn_drv_default_suspend / resume | — | 24718 / 24720 |

两库同族：rm_mount 两机相差 0x50，函数尺寸同量级。**符号存在不等于语义相同**——pg_ctl 命令号、
updatepginfo 行为、rm_reject 判定条件需逐函数比对后才能照搬 A7M4 的实现分支。

## 2. devctrl vtable 布局：低位槽一致、高位三槽有真实差异

静态反汇编直接证据：

- `mcmn_drv_readv`（FX30 1e690）：`1e8a8 ldr x0,[x19,#40]`（句柄 +40 → devctrl 指针），
  `1e8c4 ldr x5,[x0,#1784]`，`1e8c8 blr x5`。**1784 = 0x6f8，即 A7M4 的 readv 槽位。**
  分发链 `句柄+40 → devctrl`，与 A7M4 同一间接模式。
- `mcmn_drv_default_writev`（FX30 23980）：`23a60 ldr w0,[x19,#1732]`，**1732 = 0x6c4，
  即 A7M4 的 max_io_bytes 字段**（32 位读），此处 x19 为 devctrl 本体。

A7M4 移植清单对照表（分发侧 = 公开分发器反汇编提取的 `blr [devctrl,#off]`，为主证据；安装侧 = rm_open 写入，为交叉佐证）：

| A7M4 偏移 | 用途（A7M4 语义） | FX30 实测分发偏移 | 差异 |
|---|---|---|---|
| +0x6c4 | max_io_bytes（u32，16 MiB 上限） | +0x6c4（default_writev 23a60 `ldr w0,[x19,#1732]`） | 0 ✅ |
| +0x6d8 | release | 安装侧佐证：rm_open 3bb60 `str x0,[x19,#1752]`（1752=0x6d8） | 待分发侧核对 |
| +0x6e8 | updatestatus | 间接佐证：default_writev 23990 `blr [x0,#1768]`（1768=0x6e8） | 待分发侧核对 |
| +0x6f8 | readv | +0x6f8（readv 1e8c4 `blr [x0,#1784]`） | 0 ✅ |
| +0x708 | writev | +0x708（writev 分发器内提取） | 0 ✅ |
| +0x718 | flush | +0x718（flush 分发器内提取） | 0 ✅ |
| +0x750 | suspend | **+0x778**（suspend 1f07c `blr [x0,#1912]`；rm_open 3bb88 同址安装佐证） | **+0x28 ⚠️** |
| +0x770 | pg_ctl | **+0x768**（pg_ctl 1c9f0 `blr [x0,#1896]`） | **-8 ⚠️** |
| +0x798 | discard | +0x798（discard 分发器内提取） | 0 ✅ |
| +0x7b8/+0x7c8/+0x7d8 | areadv/awritev/aflush | +0x7b8/+0x7c8/+0x7d8（areadv 1eb58 / awritev 1e214 / aflush 1e400 提取） | 0 ✅ |
| +0x7f0 | setpgtype | **+0x7e8**（setpgtype 1ed14 `blr [x0,#2024]`） | **-8 ⚠️** |

**核心结论：低位槽（0x6c4..0x718、0x798）与 A7M4 完全一致，但 suspend/pg_ctl/setpgtype
三个槽真实不同。照搬 A7M4 偏移会把 hook 装错位置——0x770/0x7f0 在 FX30 上不是分发槽，
写入即破坏相邻数据且 hook 永不触发。** 所有分发均经 `句柄+40 → devctrl` 同一间接模式。
**其他已证字段**：pgMode +0x67c 与 A7M4 一致（updatepginfo_write 23748 `ldr w0,[x21,#1660]`，1660=0x67c）。
scsi_open（3e4f8）安装侧出现的偏移：0x6c4/0x6d8/0x6e0/0x718/0x770/0x800——印证 vtable 在 open 时按驱动填充、
表结构延伸到至少 +0x800；其中 0x770/0x800 等 FX30 条目说明该表比 A7M4 hook 清单更大，逐点核对不可或缺。

未核对槽位在装机前必须用同一方法（公开分发器反汇编 + 运行时读回）逐点确认；
0x710（default_writev 内部调用）等辅助槽的存在说明表内还有未命名条目，不能按等差外推。

## 3. 装机前的运行时复核设计（必须，不可替代静态核对）

移植实现加载后、安装任何 hook 前，逐槽读回现有值并满足全部条件才继续：

1. 目标槽现值必须落在 libInfraMediaCommon 的 .text 范围内（用 dl_iterate_phdr 取真实加载基址）；
2. 关键槽现值应等于对应 default 实现导出地址（readv→default_readv 等）或 rm_ 实现；
   不符即 foreign 状态，拒绝接管（与 Pilot 既有 foreign/mixed 纪律一致）；
3. 保存全部原值用于卸载恢复；恢复失败视为事故，不静默继续。

## 4. 与 A7M4 的结构性差异（移植不能照搬的部分）

- **装机方式**：A7M4 用磁盘补丁（追加 RX/RW PT_LOAD 段 + .text.upin_abi 固定 VA 0x80200）。
  FX30 走 Pilot 模块路线，应为**运行时内存补丁**（dl_iterate_phdr 定位 + mprotect 改写），
  不刷固件、不留磁盘痕迹、可逆——但失去 A7M4 的固定 ABI 入口，跨模块通信用软/bus 机制另议。
- **存储栈差异**：A7M4 目标是双 RM 槽（SD/CFexpress 伪装）；FX30 媒体配置表（media-mount-evidence.md §1）
  显示 `/dev/sda..sdd` 类型 7、USBDEVICE 属性 2，且 appFw 把 `media_index=3` 的设备在输入回调直接
  丢弃（media-mount-evidence.md §9.2）——**FX30 伪装目标槽位选型是独立课题，不能默认与 A7M4 相同**。
- **A7M4 hook 的 AIO/wring 引擎**（pinned zero-copy sliding window）是性能层，可后置；
  移植第一阶段只需最小代理：mount/open/reject 接管 + 直通 default 实现。

## 5. 尚缺（下阶段取证输入）

1. rm_open/rm_mount 逐指令核对：devctrl 初始化流程、rootdevctrl+0x78 语义、mutex+0x188、pgMode+0x67c；
2. pg_ctl 命令号 0..10 在 FX30 23dcc 的分支表对照 A7M4 语义；
3. MediaDetect CyclicHander 在 FX30 的注册点与 weak ret 替换可行性（media_detect_hook.c 侧）；
4. FX30 伪装目标：rm 槽索引、媒体配置属性位需补哪几项（对照 §4 的 index=3 丢弃门）；
5. EXISTMEDIADRIVER 已证为真实 SCSI 表（mcmn-evidence.md §4），但运行时表指针/项数读回仍未做。

## 复核材料

`qemu/output/dbg15/lib/libInfraMediaCommon.so`（SHA 见文首）；`readelf -Ws` 导出名表；
`aarch64-linux-gnu-objdump -d` 核对 1e690（readv）、23980（default_writev）、3ba2c（rm_open）。
仅离线静态分析，未连机。

## 6. pg_ctl 语义对照（2026-12-29 追加，静态反汇编）

`mcmn_drv_default_pg_ctl`（FX30 23dcc，2240 字节）结构：

- 入口检查 devctrl **+312** 状态字与 **+0x770** 驱动实现指针非空（+0x770 即 scsi_open 安装位之一）；
- cmd==8 或 cmd==0xa 时经 **+0x6e8**（updatestatus 槽）先行通知；
- **`pthread_mutex_lock(devctrl+0x188)`——mutex 偏移与 A7M4 完全一致**；
- cmd>0xa 拒绝；VA 4cc3c 的 11 项有符号半字跳表（基址 23eb0，偏移×4）分派 **cmd 0..10，命令号范围与 A7M4 相同**。

跳表解码（cmd → 处理器 VA）：

| cmd | VA | 已证行为 |
|---|---|---|
| 0 | 23eb8 | 写 pgMode（+1660） |
| 1/2/3 | 24058/240fc/242b0 | 各有间接调用，未细读 |
| 4 | 24518 | 调 22ae8(devctrl, **4**)——按 A7M4 语义为 PGEnter，转发驱动实现 |
| 5 | 24324 | 调 22c2c(devctrl, **5**)——PGExit 变体 |
| 6 | 24338 | 读写 pgMode，多次写回 |
| 7 | 24554 | 读 pgMode、查 +312∈{3,4} 门控，经 **+0x770** 以 w1=7 调驱动实现 |
| 8 | 245c0 | 有间接调用，未细读 |
| 9 | 24610 | 有间接调用，未细读 |
| 10 | 24650 | 未细读 |

**结论：FX30 的 pg_ctl 命令号体系与 A7M4 文档语义相容（4=PGEnter、5/7=PGExit 变体），
default 层是带状态校验/通知/互斥的包装器，真正的命令执行转发给 +0x770 的驱动私有实现。**
移植含义：A7M4 在 vtable 槽（FX30=+0x768）拦截 pg_ctl 做 drain/fsync 包裹即可，
不必替换驱动私有实现；但 9 号命令的语义、cmd 9 是否也是 PGExit 变体（A7M4 文档列 5/7/9），
以及 22ae8/22c2c/+0x770 目标的细节仍未核，实现前必须逐命令读完。

## 7. 伪装槽位选型取证增量（2026-12-29 追加）

MediaCommon 内嵌设备名：`/nondev/rm1`、`/nondev/rm2`、`/nondev/rm3`（字符串 4f698/4f6a4/4f6b0）
及 `/dev/sda..sdd`（4e097 起）。结合 media-mount-evidence.md §8（冷启动 SLOT_1→rm3、SLOT_2→rm2），
**FX30 至少有三个 RM 后端实体，rm1 的身份未定**（候选：内部存储/第三个逻辑槽，需查设备表项）。
槽位选型关键输入：mcmn_drv_rm_getrmindex（38fc4）的索引↔槽位映射、rm 设备表项的 32 字节 stride 记录、
以及 A7M4 式设计（hook rm_open/rm_mount 把选定槽后端重定向到 USB SSD，不改媒体属性）在 FX30
是否可行——该设计不动 media_index 分类，天然绕开 §9.2 的 index=3 丢弃门，是当前首选方向的
核心理由。下一轮起点：解析 rm 设备表项 + getrmindex 逻辑，确定双槽各自的 rm 索引与现状占用。

## 8. RM 代理移植设计骨架（2026-12-29，A7M4 逻辑提取 + FX30 实证对照）

### 8.1 rm 索引映射（FX30 getrmindex 38fc4 全解码）

`memcmp(path,"/nondev/rm",10)` 后取 +10 数字字符：**rm1→0、rm2→1、rm3→2、其余→3**。
结合冷启动证据：**物理卡槽1 = rm3 = idx2；物理卡槽2 = rm2 = idx1；rm1/idx0 不分配给物理槽，身份待查**。
与 A7M4 `usb_cmn_dev_rm_idx` 的有效域 0..2/无效 3 完全一致——索引语义可直接继承。

### 8.2 设备表结构（已证）

32 字节表项：+0 名指针、+24 open 函数。真实表 75 项中：ent63-66 `/dev/sda..sdd` → scsi_open；
ent72/73/74 `/nondev/rm1/2/3` → **rm_open 三槽共享**。ent28 `/dev/satassd` 存在且库内有完整
sata_open/mount/reject 驱动组——FX30 无 SATA 硬件，判为索尼跨机型套件残留，仅备查。

### 8.3 A7M4 hook 核心逻辑（移植蓝本）

**rm_mount hook**：root+0x68→rdevinfo、rdevinfo+8→dev_name；命中自有槽则
root+0x244=rm_idx、root+0x78=SSD 路径、root+0x248/0x270/0x278 安装 unmount/setmediapower/
checkmediaexist，**完全不碰硬件直接返回 OK**。

**rm_open hook**：dev+0x80→rootdevctrl、root+0x244→rm_idx；自有槽则 dev+0x70=路径、
`open64(path, O_RDWR|O_DIRECT|O_CLOEXEC)` fd→dev+0x98；填 dev+0xa0 媒体信息块（0xe8 字节，
伪造 CFexpress-A(idx2)/SDXC-V90(idx1) 身份）后安装全套 vtable hook。
**rootdevctrl 字段核对进展**（FX30 rm_mount 3be00 实证）：**+0x68**（rdevinfo 指针，3be10 入口即读）
与 **+0x244**（rm_idx 存储，3be38/3c024 写、3bf88 读）**与 A7M4 完全一致** ✅。
+0x78（devpath）/+0x248/+0x270/+0x278（unmount/setmediapower/checkmediaexist）在 rm_mount 内无访问
——原厂安装点在别处（候选：rm_mount4mmc 2dc8c 或 rootdev 分配初始化路径），A7M4 hook 的覆写语义
因此是"覆盖既有安装"而非"首次安装"，移植时必须先在 FX30 找到原厂安装点核对。
**rootdevctrl vtable 安装点已定位**：全库扫描证实 +0x248(unmount)/+0x270(setmediapower)/
+0x278(checkmediaexist) 在 199xx 通用 rootdev 初始化路径（mcmn_drv_open 内）以 x0 写入安装，
另有 27874/2e2f0/31164/36ed0 各驱动覆写点——**三偏移与 A7M4 完全一致** ✅。
A7M4 hook 的覆写语义成立：在原厂安装之后替换为代理实现即可。
dev 侧布局**已证** ✅：+0x70 devpath（rm_open 3ba70 写）、+0x80 rootdevctrl 反链（rm_open 内 8 处访问）、
**+0x98 fd 契约**——default_readv_impl 22a64 / default_writev_impl 22870 均从 +152 取 fd，
A7M4 hook 的 open64→dev+0x98 直通设计成立。+0xa0 媒体信息块布局是唯一剩余未证结构，
但因信息块由 hook 全权伪造、消费方是上层通用代码，风险最低。
**结构清点至此完成，移植实现所需全部布局证据已齐。**

### 8.4 vtable 安装清单（FX30 修正版——已证偏移，禁止照搬 A7M4）

| 安装项 | FX30 偏移 | 备注 |
|---|---|---|
| max_io_bytes=16MiB | +0x6c4 | ✅ 布局一致 |
| release | +0x6d8 | ✅ 一致（rm_open 3bb60 安装佐证） |
| updatestatus | +0x6e8 | ✅ 一致（间接佐证） |
| readv/writev/flush | +0x6f8/0x708/0x718 | ✅ 一致 |
| **suspend** | **+0x778** | ⚠️ FX30 专有（分发+安装双侧实证；A7M4 为 0x750） |
| **pg_ctl 实现** | **+0x768** | ⚠️ FX30 专有（A7M4 为 0x770） |
| discard | +0x798 | ✅ 一致 |
| areadv/awritev/aflush | +0x7b8/0x7c8/0x7d8 | ✅ 一致（async 可用时安装） |
| **setpgtype** | **+0x7e8** | ⚠️ FX30 专有（A7M4 为 0x7f0） |
| +0x770 驱动私有 pg_ctl | A7M4 置 0 | FX30 语义待核——default_pg_ctl 入口查其非空，scsi_open 也安装此位 |

dev+0x678=8、+0x67c(pgMode)=0 按 A7M4；FX30 的 0x678 语义未核。

### 8.5 伪造身份块（dev+0xa0，0xe8 字节）

A7M4 值表已提取（+0x00=0x60、+0x04 只读标志、+0x10/0x18 扇区参数、+0x28 速率上限、
+0x4c/+0x50/+0x94 设备类型：idx2=CFexpress-A(0x8701/0xf0/0x09)、idx1=SDXC-V90(0x8202/0xf0/0x07)）。
**FX30 布局未证**——需在 FX30 nvme_open/sd 路径对照这些信息字段是否同布局；
FX30 是否区分 CFexpress（FX3x 双槽均为 CFexpress-A/SD 复合）决定身份值的适用性。


### 8.6 FX30 6.01 release 与 unmount 静态复核（2026-12-30）

本地 `libInfraMediaCommon.so` SHA-256 `1ddec7e4d903eaca7cdc7901936b99a9bf97bc52f67259cd3ebb3ee60620b40b`。
`0x197d8–197dc` 经 GOT `0x70e58` 安装 default_release；`0x1937c–1938c`、`0x19b04–19b0c` 经 dev+0x6d8 传 dev 调用。
`0x233e0–23424` 关闭非 -1 fd，回填 -1，并清空信息块；正常返回 0 **不证明 close 错误已上报或媒体落盘**。
`0x18ba0–18bb0` 通过 root+0x248 调 unmount(root)。代理仅在原厂发起该回调、对象前像匹配且无活动句柄时恢复根对象。
`0x25534–25550` 的 getsizero 输出逻辑扇区大小、扇区数、只读位；当前只接受 512 字节且与枚举容量一致的盘。
安装器表项位于 GNU_RELRO；测试只在合成内存做前像/拒绝/恢复检查，不证明真机改写时线程已静止。

### 8.7 真机验证突破（2026-12-30，v7–v9，FW 6.01 实测）

槽 2 外录**全链打通**：会话上电 → 事件注入 → 原厂挂载 → 照片/视频录制 → 回放正常。

**post-open 校验关卡（generic open 0x196a0 内）**：info 块字段全部通过后，
`0x19e74 ldr [x19,#2032]`（**十进制 2032 = 0x7f0**，非 0x7f8——objdump 立即数
为十进制，v6 曾因此写错槽位）要求驱动私有 setpgtype 实现非空，否则 error 0x4e8
→ release(0x19b0c)+unmount(0x19a74) → `--E-`。generic open 显式清零该槽，
rm_open 才会装驱动实现；代理补装 dummy 默认实现（base+0x25d60）后放行。
同函数还要求 dev+0x7e0(dec2016) 非空（err 0x4da），由 setup_async/模板路径满足。

**视频重启根因（v8 vtable 追踪定位）**：setpgtype 默认实现（0x25d60 区域）
在 AIO 模式分支 `0x25f04 str x0,[x22,#1904]` 把 dev+0x770 改写为 AIO pg_ctl
实现（0x25804）。该实现所有 cmd 入口 `0x2580c ldr x4,[x0,#2048]` 取
dev+0x800——**296B 驱动私有结构，仅真实 rm_open 安装**（dummy 0x27b00 /
nvme 0x3778c / scsi 0x3e52c 各自 malloc；mmc 不用此槽）。代理 dev+0x800=NULL
→ 私有 cmd6（public cmd6 映射，Resume/流表查询）`0x259c8 ldr x4,[x4]` 解引用
NULL → SIGSEGV → im.elf 崩溃整机重启。

**修复（v9）**：setpgtype 公共槽（+0x7e8）包装器在原厂实现返回后立即把
dev+0x770 重装回 usbp_pg_ctl_impl，私有 cmd 永不进入 AIO 实现。

**FX30 pg_ctl 双层命令空间**：公共 cmd 0..10（+0x768 default_pg_ctl
0x23dcc，跳转表 @0x4cc3c）→ 私有 cmd 0..10（+0x770 驱动实现，AIO 实现
跳转表 @0x4d310 → 0x2582c..0x25c24）。映射：pub0→pvt0 AllocWriteRange、
pub6→pvt6 Resume/流表查询（arg ~0x320B）、pub7→pvt7 等。实测录像序列：
pub0(BUSY 容错)/pub7 循环两次（开始+停止）。

**录像实际路径**：areadv/awritev/aflush 全程 0 调用——FX30 录像走**同步
writev（+0x708）→ default_writev_impl → pwrite(O_DIRECT) 直通 /dev/sda**。
/dev/sda stat 实测 432 writes / 660695 sectors（~323MB）正常落盘，回放浏览
可识别播放。setup_async（io_setup+io_submit 探测）返回 0、AIO ctx 有效，
但异步槽未被录像使用。

**仍开放**：pvt0 AllocWriteRange 返回 BUSY 未阻塞录像（原厂容错），但长录像/
多流场景的真实语义未取证；写中热拔、suspend(+0x778) 真机路径、
setpgtype pgtype≠2 分支未压测。
