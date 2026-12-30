# CP 侧录像仲裁取证（FX30 6.01 cpapp-b）

静态分析对象：`local/firmware/device/fx30_601/files/cp/cpapp-b.bin`
（SHA256 `db3a6565…`，image base `0x108000`，file offset = VA − 0x108000）。
符号索引：`local/analysis/cp/fx30_601/`（function_index / calls_xrefs / names_*）。
本轮用 Capstone 5 直接反汇编核对，结论均为静态证据，未经真机验证。

## 1. AP→CP 活动槽通知：SET_ACTIVESLOT 已完全解码

`MSG_ID_INFRABB_SYS_SET_ACTIVESLOT` 表项 → handler `0x63b9a4`（Thumb）：

```
0x63b9ac  cmp r0,#3 / bge          ; 入参下限检查，不过返回 -2
0x63b9b6  ldr r0,[r1,#8]           ; payload+8 = 槽号 ASCII 字符串指针
0x63b9b8  bl  0x5bf560             ; → strtoul(str,NULL,10) 包装
0x63b9bc  movw/movt r6=0x0131cdc4, r5=0x92840747   ; 静态邮箱结构 + 队列地址
0x63b9de  bl  0x5077e4             ; osal_valloc_msg_wait(队列, &槽, 0xc, 1)
0x63b9ee  bl  0xb36768             ; *(buf-0xc)=0x92840748 写回复门铃
0x63b9f8.. 回复 payload: {0x0d,0x20,0x21,0x04,0x0c,0x00,0x01,0x80} + BE32(slot)
```

调用链核实：`0x5bf560`(movs r2,#0xa; b 0x5bfcc0) → `0x5bfcc0`(r3=0x1123584;
b 0x5bfad8) → `0x5bfad8` 为 strtol/strtoul 本体（符号位、0x/0 前缀、ctype
`0x5c1af8`、内部 `0x14ee3c` 全部吻合）。

**结论**：CP 对 SET_ACTIVESLOT 只是 `strtoul` 解析 + 回执，**不做任何
槽位有效性/介质存在性门控**。这是纯通知——"AP 说活动槽是 N"，CP 记录并 ACK。
对外录的含义：CP 侧不存在独立的"这张卡是真的吗"检查；介质仲裁完全在 AP 的
MediaCommon/MediaDetect 层（正是我们代理 hook 的位置）。

## 2. 录像触发链：cateID 主循环 → JudgeRecStart

`cateID` `0x1c02e8`（Thumb）为 CP 视频/录像状态机循环：

- `0x1c0372` 读状态块 `*(0x115b0d0+0x5c)`，为 0 跳过整段
- `0x1c0398` 取 `+0x88` 与 `+0xa4` 两个标志字节，OR 后 `lsls #0x18` 非零
  → `bl 0x1a269c` **JudgeRecStart**
- `+0xa5`/`+0xa6` 走 `0x62d0de`/`0x62d142` 判定后分别组消息
  （栈上构造 {fn=0x638f49/0x6394f5/0x63952b} 事件，经 `0x1c5800` 投递）

JudgeRecStart 直接调用仅 8 个目标：`0x1a276e`、`0x1a34e8`
（FRC/RECV_CreateStartTimeRaw 时间戳族）、`0x62d76a/0x62d780/0x62d7a4/
0x62ea50/0x64342c/0x643476`（均无符号名）。**无直接媒体/槽位符号调用**——
存储目标不在此层解析。

## 3. SetDataStorage `0x39aa88`：表分派，无直接调用者

- Thumb，零直接 callsite；函数体内 `0x39aad0/0x39ab24/0x39ab76` 三处自引用
  → 由 adr/表项分派（与 MSG_ID 分派表同构）
- 命名候选即 `SetDataStorage` 本身；语义推断为"设置录像数据存储"入口，
  大概率由 AP 的 VIDEO_SET_REC_FORMAT / 媒体相关 MSG_ID 触发

## 4. 相关 MSG_ID 清单（tables_named）

`VIDEO_REQUEST_REC_START`、`VIDEO_TRIGGER_REC_START`、
`SYS_SET_LAST_FRAME_POS_IN_ACTIVE_MEDIA`、`VIDEO_SET_MEDIA_ERROR`、
`VIDEO_SET_REC_FORMAT*`、`MSG_ID_INFRABB_SYS_SET_ACTIVESLOT`。
录像启动请求由 AP 发起，CP 状态机消费。

## 5. 对外录的判定

| 问题 | 静态结论 | 置信度 |
|---|---|---|
| CP 是否独立校验介质真伪 | 未见——仲裁在 AP 层 | 中（静态） |
| CP 是否需要 SET_ACTIVESLOT 才能录像 | 未见强制依赖；它是通知+ACK | 中 |
| 录像目标槽谁说了算 | AP MediaCommon（我们已 hook） | 高 |
| CP 拒绝代理槽的风险点 | SetDataStorage 表分派路径、VIDEO_SET_MEDIA_ERROR 上报 | 待真机 |

**下一步（真机）**：录像开始时抓 CP 日志/状态块 `0x115b0d0` 的 +0x88/+0xa4
标志迁移与 VIDEO_SET_MEDIA_ERROR 是否上报；若 CP 侧报媒体错，回查
SetDataStorage 分派表的调用者与参数来源。

## 6. 复现

```python
# capstone 5, Thumb 模式, base 0x108000
# handler:  va=0x63b9a4  size~0x88
# strtoul 链: 0x5bf560 → 0x5bfcc0 → 0x5bfad8
# cateID:    va=0x1c02e8  JudgeRecStart 调用点 0x1c03a6
# 状态块:    0x115b0d0  (+0x5c 使能, +0x88/+0xa4 触发 JudgeRecStart)
```
