"""Offline regression for selected FX30 6.01 still-photo CP instructions.

Requires Unicorn 2 and a pinned FX30 cpapp-b.bin. No camera access, no OS,
MMIO, queue, scheduler, image or file writer. Fixtures stand in for those.
"""
import argparse
import hashlib
from pathlib import Path
from struct import pack, unpack

from unicorn import (Uc, UC_ARCH_ARM, UC_ARCH_ARM64, UC_MODE_ARM, UC_MODE_THUMB,
                     UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE)
from unicorn.arm64_const import (UC_ARM64_REG_PC, UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                 UC_ARM64_REG_X19, UC_ARM64_REG_X20,
                                 UC_ARM64_REG_X21, UC_ARM64_REG_X24, UC_ARM64_REG_X25, UC_ARM64_REG_X26)
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R10, UC_ARM_REG_SP)

STOCK = '2877ba56332e9157bfea7610b2ac8561e6edfbea9c26ff8bafa0531f8fe3a247'
DEVICE = 'db3a6565e77861a6bc4f485d29808869c64b076e9b406add9f7970743c7250e7'
BASE = 0x108000
# Synthetic objects, never camera addresses.
C, W, PARAM, STATE, TABLE, SP, END = (0x2000000, 0x2008000, 0x2009000, 0x200a000,
                                     0x200a100, 0x200f000, 0x2010000)
SEQ = 0x12345678
REGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)


def check(actual, expected):
    if actual != expected:
        raise ValueError(f'CP replay: got {actual!r}, expected {expected!r}')


def logical_sources(ap):
    """Recover packet bytes and the OSAL sender argument; never run transport."""
    from photo_ap_static import STOCK as AP_STOCK
    check(hashlib.sha256(ap).hexdigest(), AP_STOCK)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    for page in (0x2e32000, 0x2e35000, 0x2e36000, 0x2eaf000, 0x3978000):
        cpu.mem_map(page, 4096, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_write(page, ap[page:page+4096])
    cpu.mem_map(PARAM, 4096, UC_PROT_READ | UC_PROT_WRITE)
    def run(start, stop):
        cpu.emu_start(start, stop, count=64)
        check(cpu.reg_read(UC_ARM64_REG_PC), stop)

    packets = {}
    senders = set()
    for selector in range(6):
        pair = []
        for start, stop, code in ((0x2e35f5c, 0x2e35fdc, 0x4038), (0x2e35dec, 0x2e35e68, 0x4039)):
            cpu.mem_write(PARAM, pack('<3I', SEQ, selector, 123))
            cpu.reg_write(UC_ARM64_REG_X0, PARAM)
            cpu.reg_write(UC_ARM64_REG_SP, PARAM+4096)
            run(start, stop)
            kind, cmd, ident, source, extra = unpack('<BxHIB3xI', cpu.mem_read(PARAM+4080, 16))
            check((kind, cmd, ident, extra), (5, code, SEQ, 123))
            packets.setdefault(source, {})[code] = bytes(cpu.mem_read(PARAM+4080, 16))
            # Skip logs, shared state setup and locks. Check the destination
            # and inspect x1 just before osal_set_msg_src (not the payload).
            run(0x2e35ff0 if code == 0x4038 else 0x2e35e6c, 0x2e3208c)
            run(0x2e321bc, 0x2eafda4)
            check((cpu.reg_read(UC_ARM64_REG_X0), cpu.reg_read(UC_ARM64_REG_X2)), (0x90040193, 16))
            cpu.reg_write(UC_ARM64_REG_X0, 0)  # synthetic allocation success
            run(0x2eafda8, 0x2eafe04)
            senders.add(cpu.reg_read(UC_ARM64_REG_X1))
            pair.append(source)
        check(pair[0], pair[1])
    check(list(packets), [2, 10, 12, 8, 9, 3])
    check(senders, {0x80020002})
    return packets, senders.pop()


def check_model_shutter(ap, packets):
    """Replay the FX30 PC shutter call sites through the stock model.

    Locks/logging, notifications, allocation and the scheduler are stand-ins.
    Dispatch each queued 5e before the next edge; this ordering is NOT proven
    on the body. No OSAL calls, memory patches or device access.
    """
    from unicorn import UC_HOOK_CODE
    from unicorn.arm64_const import UC_ARM64_REG_X29
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    # Only restore executable pages used by these original instruction spans.
    for page in (0x1d17000, 0x1d1f000, 0x2767000, 0x2821000, 0x2822000,
                 0x2762000, 0x27c4000, 0x292f000, 0x2930000, 0x2932000,
                 0x2935000, 0x2938000, 0x2947000, 0x2a4e000, 0x273d000, 0x271a000,
                 0x2c36000, 0x2dcd000, 0x2dd8000, 0x2e35000, 0x2e36000, 0x3978000):
        cpu.mem_map(page, 4096, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_write(page, ap[page:page+4096])
    for page in (0x8220000, 0x822a000, 0x822b000, 0x822e000, 0x8230000,
                 0x831e000, 0x831f000, 0x8320000, 0x8369000, 0x4776000, PARAM):
        cpu.mem_map(page, 4096, UC_PROT_READ | UC_PROT_WRITE)
    write, read = cpu.mem_write, cpu.mem_read
    setreg, reg = cpu.reg_write, cpu.reg_read
    write(0x822ad98, pack('<I', 2))  # still mode
    write(0x82309cc, pack('<I', 1))  # EE running
    write(0x8220020, b'\x01')         # sequence manager available
    write(0x822b294, pack('<I', 123))  # fixture acquire_id
    write(0x4776a80, pack('<Q', 0x46f78c8))
    obj, request, instance = PARAM+32, PARAM+128, PARAM+512
    # Skip only identified calls. Unexpected control flow must fail.
    skip = {0x2822244, 0x282224c, 0x2822254, 0x282217c, 0x28221b8,
            0x2821d4c, 0x27c49e8, 0x2821d6c, 0x27c4a3c, 0x2821da8,
            0x2821db0, 0x2821db8, 0x2821dc0, 0x273da4c, 0x273da5c,
            0x2c36ab0, 0x2c36adc, 0x2c36b3c, 0x2dcd44c, 0x2dcd480,
            0x2dcd500, 0x2dd87c0, 0x2dd8800, 0x2e35fdc}

    def stub(_, pc, size, data):
        if pc in (0x271ad84, 0x2c36ad0):
            setreg(UC_ARM64_REG_X0, request if pc == 0x271ad84 else SEQ)
        elif pc not in skip:
            return
        setreg(UC_ARM64_REG_PC, pc+4)

    cpu.hook_add(UC_HOOK_CODE, stub)
    def run(start, stop):
        setreg(UC_ARM64_REG_SP, PARAM+4096)
        cpu.ctl_flush_tb()
        cpu.emu_start(start, stop, count=600)
        check(reg(UC_ARM64_REG_PC), stop)

    for down, site, cmd in ((1, 0x1d17a6c, 0x4038), (0, 0x1d1fb94, 0x4039)):
        setreg(UC_ARM64_REG_X29, PARAM)
        setreg(UC_ARM64_REG_X19, obj)
        run(site, 0x273da78)
        check(read(0x822aecc, 1), bytes([down]))
        check(unpack('<I', read(0x822aeb8, 4))[0], 3)
        check(unpack('<IIQIB', read(request, 21)), (0x5e, 1, 0, 3, 1))
        write(instance+8, bytes(read(request, 4)))
        setreg(UC_ARM64_REG_X0, instance)
        setreg(UC_ARM64_REG_X1, request+16)
        run(0x2c36a9c, 0x2c36b48)
        check(unpack('<Q', read(instance, 8))[0], 0x46f78d8)
        setreg(UC_ARM64_REG_X0, instance)
        run(0x2dcd404, 0x2e35fec if down else 0x2e35e68)
        check(bytes(read(reg(UC_ARM64_REG_X29)+0x40, 16)), packets[8][cmd])
    print('AP PC model: paired caller -> 5e -> original constructor -> source 8 START/END (ordered fixture)')


def check_group(ap, seal, prepared, review):
    """Feed the CP packet to the stock AP normal counter, without any MPR call."""
    from photo_ap_static import STOCK as AP_STOCK
    check(hashlib.sha256(ap).hexdigest(), AP_STOCK)
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    for page in (0x2db8000, 0x2dbd000, 0x2dc2000, 0x2dc3000, 0x2e2c000, 0x2e2e000):
        u.mem_map(page, 4096, UC_PROT_READ | UC_PROT_EXEC)
        u.mem_write(page, ap[page:page+4096])
    state, group, packet, payload = 0x100000, 0x100580, 0x100600, 0x100700
    u.mem_map(state, 4096, UC_PROT_READ | UC_PROT_WRITE)
    u.mem_write(state+0x4b0, pack('<Q', group))
    # Keep the review queue head separate from the still group and the
    # 1007 payload. Run the stock 1005 unpacker and review assignment only.
    head, info = state+0x800, state+0x900
    u.mem_write(state+0x500, pack('<Q', head))
    u.mem_write(packet, review)
    u.reg_write(UC_ARM64_REG_X19, packet)
    u.reg_write(UC_ARM64_REG_X20, info)
    u.emu_start(0x2e2cf80, 0x2e2cf88, count=2)
    check(u.reg_read(UC_ARM64_REG_PC), 0x2e2cf88)
    u.reg_write(UC_ARM64_REG_X21, state)
    u.reg_write(UC_ARM64_REG_X26, info)
    u.emu_start(0x2db8bcc, 0x2db8bf0, count=9)
    check(u.reg_read(UC_ARM64_REG_PC), 0x2db8bf0)
    last = unpack('<Q', u.mem_read(head, 8))[0]
    check(last, 39)
    u.mem_write(packet, seal)
    u.reg_write(UC_ARM64_REG_X19, packet)
    u.reg_write(UC_ARM64_REG_X20, payload)
    u.emu_start(0x2e2ea00, 0x2e2ea08, count=2)  # 1007 +c -> 64-bit target
    check(u.reg_read(UC_ARM64_REG_PC), 0x2e2ea08)
    total = unpack('<Q', u.mem_read(payload, 8))[0]
    # Original target vs a synthetic selected group. Changing the latter
    # alone does not close review. No message is sent to a camera.
    for entries, target, index in ((prepared, total, last), (total, total, last),
                                   (prepared, prepared, last), (prepared, prepared, prepared-1)):
        u.mem_write(payload, pack('<Q', target))
        u.mem_write(group, pack('<QQq', 0, 0, -1))
        u.reg_write(UC_ARM64_REG_X19, group)
        for _ in range(entries):
            u.emu_start(0x2dbd598, 0x2dbd5b4, count=7)  # one cap_data_entry_proc_normal
            check(u.reg_read(UC_ARM64_REG_PC), 0x2dbd5b4)
        u.reg_write(UC_ARM64_REG_X20, state)
        u.reg_write(UC_ARM64_REG_X24, payload)
        u.reg_write(UC_ARM64_REG_X25, group)
        # Nonempty ordinary group, no prior count. Execute through b.ne.
        u.emu_start(0x2dc2df8, 0x2dc2e1c, count=9)
        check(unpack('<QQ', u.mem_read(group+8, 16)), (entries, target))
        check(u.reg_read(UC_ARM64_REG_PC), 0x2dc2e1c if entries == target else 0x2dc2e6c)
        # Test pop eligibility separately, without executing GroupingEnd.
        u.emu_start(0x2dc2e6c, 0x2dc2e78, count=3)
        check(u.reg_read(UC_ARM64_REG_PC), 0x2dc2e78 if entries == target else 0x2dc2edc)
        u.mem_write(head, pack('<Qq', index, -1))
        u.reg_write(UC_ARM64_REG_X26, head)
        u.emu_start(0x2dc2f34, 0x2dc2f48, count=5)
        check(unpack('<QQ', u.mem_read(head, 16)), (index, target))
        u.reg_write(UC_ARM64_REG_X19, head)
        u.emu_start(0x2dc2f70, 0x2dc2f80, count=4)
        check(u.reg_read(UC_ARM64_REG_PC), 0x2dc2f80 if index+1 == target else 0x2dc366c)
        print(f'AP normal group: {entries}/{target}, pop eligible: {entries == target}, '
              f'review index {index}, equality: {index+1 == target}')


def replay(image, ap=None, *, device=False):
    check(hashlib.sha256(image).hexdigest(), DEVICE if device else STOCK)
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    # Only map the pages containing the routines and their inline switch tables.
    for page in (0x40b000, 0x40c000, 0x427000, 0x428000, 0x429000, 0x42a000, 0x42c000,
                 0x433000, 0x435000, 0x436000,
                 0x441000, 0x446000, 0x44d000, 0x459000, 0xa36000, 0xa37000, 0xa38000, 0xa39000, 0xa63000,
                 0xa5f000, 0xa65000, 0xa66000, 0xa67000, 0xa6a000, 0xa6b000, 0xa6d000, 0xa6e000, 0xb68000):
        u.mem_map(page, 4096, UC_PROT_READ | UC_PROT_EXEC)
        u.mem_write(page, image[page-BASE:page-BASE+4096])
    for addr, size in ((0x1049000, 4096), (0x12bc000, 8192), (0x1547000, 4096),
                       (0x154c000, 4096), (0x1550000, 4096), (0x155a000, 4096), (0x155d000, 4096),
                       (0x1594000, 4096), (0x15ce000, 4096), (0x1615000, 4096), (C, END-C)):
        u.mem_map(addr, size, UC_PROT_READ | UC_PROT_WRITE)

    def put(addr, value):
        u.mem_write(addr, pack('<I', value))

    def word(addr):
        return unpack('<I', u.mem_read(addr, 4))[0]

    def segment(start, stop):
        u.emu_start(start | 1, stop, count=1000)
        check(u.reg_read(UC_ARM_REG_PC), stop)
        return u.reg_read(UC_ARM_REG_R0)

    def call(start, *args, stop=END):
        u.reg_write(UC_ARM_REG_LR, END | 1)
        u.reg_write(UC_ARM_REG_SP, SP)
        for i, reg in enumerate(REGS):
            u.reg_write(reg, args[i] if i < len(args) else 0)
        return segment(start, stop)

    # Real DMM operations on one synthetic Unit. Never execute an extent
    # release, free-ring update, transport, or an OS primitive.
    unit = TABLE + 0x100
    put(0x1594018, unit - 3*0x40)
    handle = 0x8000 | (7 << 10) | 3
    def seed(refs, delayed=0, state=1):
        u.mem_write(unit, pack('<IIBBBBHH', 0x50505, 99, refs, 0, delayed, 7, state, 1))

    def counts():
        return unpack('<BBBBHH', u.mem_read(unit+8, 8))

    seed(1)
    for kind, h in ((0x50504, handle), (0x50505, handle ^ 0x400), (0x50505, 0xffff)):
        check(call(0xb6894c, kind, h) != 0, True)
        check(counts(), (1, 0, 0, 7, 1, 1))
    check(call(0xb6894c, 0x50505, handle), 0)
    check(counts(), (2, 0, 0, 7, 1, 1))
    check(call(0xb68daa, handle), 0)
    check(counts(), (1, 0, 0, 7, 1, 1))
    seed(255)
    check(call(0xb6894c, 0x50505, handle) != 0, True)
    check(counts(), (255, 0, 0, 7, 1, 1))
    seed(1, delayed=2)
    check(call(0xb68daa, handle), 0)
    check(counts(), (0, 0, 2, 7, 4, 1))
    check(call(0xb68ee2, handle), 0)
    check(counts(), (0, 0, 1, 7, 4, 1))
    call(0xb68ee2, handle, stop=0xb68e92)
    check(counts(), (0, 0, 0, 7, 0, 1))
    print('DMM: share 1->2, Free OK still 1; delayed Free OK in state 4; state 0 BEFORE extent release')

    # Stage 4 retirement can reduce occupancy without unlinking the job.
    # An empty active list even follows the diagnostic path to a true return.
    stage, node = STATE + 0x200, STATE + 0x300
    put(stage+0x14, node)
    put(stage+0x1c, 1)
    put(stage+0x2c, 0x101)
    put(node+8, W)
    put(node+0x10, 0x10000)  # ordered retirement temporarily blocked
    check(call(0xa66f86, stage, W), 0)
    check((word(stage+0x1c), word(stage+0x2c), word(node+0x10)), (1, 1, 0x10001))
    put(stage+0x1c, 0)
    call(0xa66f86, stage, W, stop=0xa66fc0)
    check(segment(0xa66fc4, END), 1)  # skip logging only
    print('Stage 4: occupancy 0 with active count 1; empty-list diagnostic returns 1 if logger returns')

    # S1-ready re-arbitration. Stop the positive control BEFORE notifying 3026.
    put(STATE+4, TABLE)
    put(TABLE+4, 0x40b451)
    check(call(0xa3863e, STATE), 0)
    check(word(STATE+0x10), 0)
    put(TABLE+0x14+16, 1)  # fixture: normal S2 candidate already present
    check(call(0xa37534, TABLE), 1)
    check(call(0xa3863e, STATE, stop=0xa386ca), 1)
    print('S1 recheck: no candidate -> return 0; candidate 1 -> 3026 boundary (not a grant)')

    # The two inputs share one source selector. Exercise every two-source
    # combination; do not run the notification or capture-start routines.
    priority = [0, 6, 6, 10, 3, 2, 1, 7, 8, 11, 5, 4, 9]
    check([call(0x40b450, i) for i in range(13)], priority)
    put(TABLE+0x14+16, 0)
    for i in range(1, 13):
        put(TABLE+0x14+16*i, 1)
        for j in range(i+1, 13):
            put(TABLE+0x14+16*j, 1)
            check(call(0xa37534, TABLE), i if priority[i] >= priority[j] else j)
            put(TABLE+0x14+16*j, 0)
        put(TABLE+0x14+16*i, 0)
    gate = STATE+0x40
    put(STATE+8, gate)
    for s1 in (0, 1, 10):
        put(gate+4, s1)
        for s2 in range(1, 13):
            allowed = s2 == 7 if not s1 else (s2 == 4) == (s1 == 10)
            check(call(0x40b3bc, gate, s2), int(allowed))
    # Even a compatible pair does not override a live release lock.
    put(gate+4, 1)
    u.reg_write(UC_ARM_REG_R4, 2)
    u.reg_write(UC_ARM_REG_R5, STATE)
    for locks, stop in ((1, 0xa38758), (0, 0xa386fe)):
        put(gate+8, locks)
        segment(0xa386e6, stop)
    print('CP: 66 source pairs select one winner; S1 combination and release lock checked separately')

    if ap is not None:
        # Do not confuse a theoretical tie with reachability. In the
        # body-mapped fixture the CP receiver checks mapping BEFORE selection.
        packets, sender = logical_sources(ap)
        check_model_shutter(ap, packets)
        print(f'AP 4038/4039: destination 90040193, osal_set_msg_src {sender:08x}')
        manager = STATE + 0x1000
        mapping = manager + 0x158
        for body in (1, 0):
            for src in (2, 10):
                u.mem_write(manager, bytes(0x300))
                put(mapping+0xc, body)
                u.mem_write(PARAM, packets[src][0x4038])
                call(0x40b7c8, manager, PARAM, sender, stop=0x40b83e)
                check(u.reg_read(UC_ARM_REG_R2), src)
                segment(0x40b842, 0x40b8d8 if body else 0x40b97e)  # skip trace only
                check(word(mapping+0x14+16*src), 0)
                if body:
                    segment(0x40b8d8, 0x40b8da)  # before negative reply
        print('CP 4038: mapped body rejects sources 2/10 before candidate insertion; unmapped passes first gate')

        # Paired AP packets through actual candidate insertion, selection and
        # removal. Model an already prepared body S1, not the AF/AE callbacks.
        # The ring, clock and presence of physical S2 are fixtures.
        u.mem_map(0xc12000, 4096, UC_PROT_READ)
        u.mem_write(0xc12000, image[0xc12000-BASE:0xc13000-BASE])
        arb, gate = manager+0x268, manager+0x288
        reader, ring, message = manager+0x29c, manager+0x340, PARAM+0x200
        serial, tick = SEQ, 0x12345670

        def envelope():
            # Provide a fresh, zeroed destination instead of calling the OS.
            check(tuple(u.reg_read(r) for r in REGS[1:]), (0x90040193, 0x90030001, 24))
            u.mem_write(message, bytes(24))
            put(u.reg_read(UC_ARM_REG_SP)+0x14, message)

        def start_candidate(src, slot, reevaluate=0):
            u.mem_write(manager, bytes(0x400))
            # Use the stock S1 priority functions and manager links. Omit
            # reader initialization and seed a prepared body half-press.
            call(0xa37838, manager, stop=0xa37872)
            segment(0xa37876, 0xa378d0)
            check(unpack('<3I', u.mem_read(manager+4, 12)), (0x40c205, 0x40c2ad, 0x40c319))
            check(unpack('<3I', u.mem_read(arb+4, 12)), (mapping, gate, reader))
            put(mapping+0xc, 1)
            put(manager+0x4c, 1)
            u.mem_write(manager+0x258, pack('<4I', 1, 1, 1, reevaluate))
            put(arb+0x14, 1)
            put(reader+4, ring)
            put(reader+0x14, 0x100)  # check available units
            put(ring, 8)
            put(ring+8, 2)
            put(gate+4, 1)
            u.mem_write(PARAM, packets[src][0x4038])
            call(0x40b7c8, manager, PARAM, sender, stop=0x40b83e)
            segment(0x40b842, 0x40b9ea)  # skip trace
            check(unpack('<3I', u.mem_read(manager+0x40+12*slot, 12)), (1, 0, 1))
            if reevaluate:
                segment(0x40b9ee, 0xa38570)  # S1 source update, not a second S1-down
                check(u.reg_read(REGS[0]), slot)
                segment(0xa38574, 0x40ba28)  # skip external S1 update notification
            else:
                segment(0x40b9ee, 0x40ba28)
            check((word(gate+4), word(manager+0x258)), (slot, slot) if reevaluate else (1, 1))
            check(unpack('<4I', u.mem_read(mapping+0x14+16*src, 16)), (1, serial, sender, 0))

        # Counterfactual END with an inserted but ungranted candidate. Do
        # not assume the scheduler actually interleaves these two handlers.
        sources = ((3, 3), (8, 17), (9, 19), (12, 22))
        for src, slot in sources:
            start_candidate(src, slot)
            u.mem_write(PARAM, packets[src][0x4039])
            call(0x40bbf0, manager, PARAM, sender, stop=0x40bc60)
            if src in (3, 9):
                segment(0x40bc64, 0x40bd70)
                flag = 0x2cc if src == 3 else 0x2ce
                check(u.mem_read(manager+flag, 1)[0], 1)
                print(f'CP source {src}: pre-grant END deferred, candidate still present')
            else:
                check(segment(0x40bc64, 0xa375c0), serial)  # before negative reply
                print(f'CP source {src}: pre-grant END reaches reply before removal')
            check(word(mapping+0x14+16*src), 1)

        for src, slot in sources:
            for body, refresh in ((0, 0), (0, 1), (1, 0), (1, 1)):
                start_candidate(src, slot, refresh)
                segment(0x40ba28, 0xa386ca)
                check(u.reg_read(UC_ARM_REG_R4), src)
                segment(0xa386ce, 0xa386d8)  # omit notification
                segment(0xa386dc, 0xa38708)  # omit ring trace
                segment(0xa3870c, 0xa38738)  # omit event trace, stop before clock
                check((word(arb+0x10), word(arb+0x18), word(gate+8), word(gate+0x10)),
                      (src, 0x101, 0x40000, 1))
                check((word(mapping+0xe4), word(mapping+0xec), word(mapping+0x20+16*src)),
                      (src, serial, 1))  # real a37652 latch; no synthetic acknowledgement
                u.reg_write(UC_ARM_REG_R0, tick)
                segment(0xa3873c, 0xa39f4e)
                envelope()
                segment(0xa39f52, 0xa39f70)
                check(unpack('<BxHIII', u.mem_read(message, 16)), (2, 0x300c, serial, src, tick))
                # No dispatch. Skip trace/send/destructor, run the real grant
                # tail, including the two bytes consulted by the END handler.
                segment(0xa39f86, 0xa3793a)
                check(word(manager+0x2cc), 0x01000100)
                # Simulate body candidate absent/present at END.
                put(mapping+0x24, body)
                check(call(0xa37534, mapping), src)
                u.mem_write(PARAM, packets[src][0x4039])
                call(0x40bbf0, manager, PARAM, sender, stop=0x40bc60)
                segment(0x40bc64, 0xa39fb4)
                check(unpack('<4I', u.mem_read(mapping+0x14+16*src, 16)), (0, serial, sender, 0))
                check((u.reg_read(UC_ARM_REG_R4), word(arb+0x18), word(gate+0x10)), (body, 0x100, 0))
                envelope()
                segment(0xa39fb8, 0xa39fd4)
                check(unpack('<BxHI', u.mem_read(message, 8)), (2, 0x300d, 0))
                check(call(0xa37534, mapping), body)
            print(f'CP source {src}: S1 slot {slot}, conditional 300c; END builds 300d even with body S2')

        # Invalidate translated blocks spanning the next, earlier stop PC.
        u.ctl_flush_tb()
        # Candidate flags only: no assumption that the handler grants a press.
        # Use a body-source-1 fixture and check the branch BEFORE ending a shot.
        for source in packets:
            put(TABLE+0x14+16*source, 1)
            put(TABLE+0x14+16, 1)
            put(STATE+0x10, source)
            put(STATE+0x18, 1)
            winner = call(0xa37534, TABLE)
            check(winner, 1 if source in (2, 10) else source)
            stop = 0xa3868a if source == 10 else 0xa386ce
            call(0xa3863e, STATE, stop=stop)
            check(u.reg_read(UC_ARM_REG_R4), winner)
            check(word(STATE+0x18), int(source != 10))
            put(TABLE+0x14+16*source, 0)
            check(call(0xa37534, TABLE), 1)
            put(TABLE+0x14+16, 0)
            print(f'AP start/end source {source}, with body 1: winner {winner}, end branch {source == 10}')
        put(STATE+0x10, 0)
        put(STATE+0x18, 0)

    # Independent fixture: a normal capture has already been granted. Supply
    # only mode and sequence; exposure/continuous numbers come from stock code.
    put(PARAM+0x134, 1)
    put(0x12bc9d8, SEQ)
    put(0x1547838, SEQ)
    put(W, C)
    put(0x12bc9d8+0xdf0, 0xfffffff0)  # synthetic S2 request tick near 32-bit wrap
    call(0xa63752, PARAM)
    check((word(0x1547868), word(0x154783c), word(0x1547848)), (1, 3, 0))
    check(call(0xa63e2a, 1), 0)
    for i in range(40):
        u.mem_write(C, bytes(0x7000))
        call(0x428604, C, stop=0x428786)
        check((word(C+0x5ae0), word(C+0x208), word(C+0x20c), word(C+0x210)), (SEQ, i, i, 1))
        # Skip the separate acquisition request; continue with the stock
        # classifier which also fills C+5f60 for the after-read selector.
        segment(0x4287b2, 0x428816)
        check(word(C+0x5f60), 1)
        check(call(0x436980, C), 3)
        # Vary the selector inputs independently. Stop before tracing.
        put(C+0x7fc, i % 2)
        put(C+0xb64, 4 if i & 2 else 0)
        call(0x435d54, PARAM, W, stop=0x435ee0)
        check(u.reg_read(UC_ARM_REG_R2), 15 + i % 2)
        call(0x433aa0, PARAM, W, stop=0x433b4c)
        check(u.reg_read(UC_ARM_REG_R2), 7 if i & 2 else 5)
    print('Mode 1: 40 numbered objects, ExposureID/ContID 0..39, read 15/16, after-read 5/7, DEV 3')

    descriptors = 0x1049778
    u.mem_write(descriptors, image[descriptors-BASE:descriptors-BASE+7*24])
    # Direct admission vs pending work. Use stock descriptors and actual
    # link/unlink instructions. Only allocator results, lock acquisition and
    # memcpy are supplied. Neither list owns a second copy of the main RAW.
    def copy_node():
        dst, src, size = (u.reg_read(r) for r in REGS[:3])
        check(size, 0x70)
        u.mem_write(dst, bytes(u.mem_read(src, size)))

    for section in (4, 5, 6):
        stage = word(descriptors+24*section)
        active, waiting, free_list = STATE+0x500, STATE+0x600, STATE+0x700
        second = W+0x80
        u.mem_write(stage, bytes(0x30))
        for head in (stage+4, stage+0x14):
            put(head, head)
            put(head+4, head)
        put(stage+0x20, free_list)
        put(stage+0x2c, 1)
        put(W+0x20, section)
        put(second+0x20, section)
        put(second, C+0x100)  # second synthetic object, only SeqID is read
        put(C+0x100+0x5ae0, SEQ)
        call(0xa65c50, section, W, 0, stop=0xa674b4)
        u.reg_write(REGS[0], active)
        segment(0xa674b8, 0xa674c4)
        copy_node()
        check(segment(0xa674c8, END), 1)
        check((word(stage+0x14), word(stage+0x1c), word(stage+0x2c),
               word(active+8), word(active+12)), (active, 1, 0x101, W, SEQ))
        call(0xa65c50, section, second, 0, stop=0xa5fde0)
        u.reg_write(REGS[0], waiting)
        check(segment(0xa5fde4, END), 0)
        check((word(stage+4), word(stage+0xc), word(waiting+8)), (waiting, 1, second))
        # Normal exit: the active node reaches the free list BEFORE its
        # callback metadata is copied. No intervening reuse in this fixture.
        put(free_list, 0)
        put(free_list+8, 0)
        call(0xa66f86, stage, W, stop=0xa6757a)
        segment(0xa67596, 0xa675a2)
        check((word(free_list), word(free_list+8)), (active, 1))
        segment(0xa675b8, 0xa6701a)
        copy_node()
        check(segment(0xa6701e, END), 1)
        check((word(stage+0x14), word(stage+0x18), word(stage+0x1c), word(stage+0x2c)),
              (stage+0x14, stage+0x14, 0, 1))
        check((word(stage+4), word(stage+0xc), word(waiting+8)), (waiting, 1, second))
        u.mem_write(stage, bytes(0x30))
    put(C+0x100+0x5ae0, 0)
    print('Stages 4/5/6: admission 1 active; 0 can mean linked waiting job, still queued after retirement')

    # Stage 5 -> 6 publication on the same W. Skip trace metadata,
    # sequence selection and both OS calls. W changes before the first send.
    for accepted in (0, 1):
        put(W+0x20, 5)
        put(W+0x24, 0x13000000)
        call(0xa662d6, W, stop=0xa66312)
        check((word(W), word(W+0x20)), (C, 6))
        segment(0xa66316, 0xa66332)
        check(word(W+0x24) >> 24, 0)
        segment(0xa66336, 0xa6635a)
        check((u.reg_read(REGS[0]), word(u.reg_read(REGS[1])+8), u.reg_read(REGS[2]),
               u.reg_read(REGS[3])), (0x154c18c, 0xa65e53, W, 0))
        u.reg_write(REGS[0], accepted)
        segment(0xa6635e, 0xa663c8 if accepted else 0xa66386)
        if accepted:
            check((u.reg_read(REGS[0]), word(u.reg_read(REGS[1])+8), u.reg_read(REGS[2]),
                   u.reg_read(REGS[3])), (0x154c1ac, 0xa65d3d, W, 5))
        check((word(W), word(W+0x20)), (C, 6))
    print('Stage 5 -> 6: W already changed before first send; separate old-stage retirement on success')

    # Standby inputs projected onto C, not a sample of an active exposure.
    unit1, unit2, unit4 = 0x50504, 0x50505, 0x5056e
    check((word(C+0x5ae4), word(C+0x5aec), word(C+0x38), word(C+0x910)), (0, 0, 0, 0))
    saved_flags = word(C+0x3c)
    put(C+0x3c, 3)
    u.mem_write(0x15ce498, b'\x01')
    check(call(0xa6da2c, C), 4)
    call(0x4271b4, C, stop=0x427282)  # before BurstCap, not just an equal result
    check((u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1)), (0, 4))
    check(segment(0x427282, END), unit2)
    put(C+0x910, 1)
    check(call(0x4271b4, C), unit1)
    put(C+0x5ae4, 1)  # bounded Mode 1 bypasses both helpers
    call(0x4271b4, C, stop=0x42724a)
    check(segment(0x42724a, END), unit2)
    put(C+0x5ae4, 0)
    put(C+0x910, 0)
    put(C+0x3c, saved_flags)
    u.mem_write(0x15ce498, b'\x00')
    for func, flag, expected in ((0x42c650, 0, [unit2, unit2, unit2, unit4]),
                                 (0x42c6a4, 0, [unit1, unit1, unit2, unit4]),
                                 (0x42c650, 1, [unit1, unit1, unit1, unit2]),
                                 (0x42c6a4, 1, [unit1, unit1, unit1, unit2])):
        check([call(func, flag, b) for b in (1, 3, 4, 15)], expected)
    check([call(0x42c404, a, b) for a in (0, 1) for b in (0, 1)], [0, 0, 0, 2])
    print('Mode 1 fixture: BurstCap(0,4) -> 0x50505; SingleCap can select the same unit')

    # Skip DMM. Supply a synthetic successful max-number response, then
    # inspect all three outgoing counters before each attempted notification.
    call(0x42aada, stop=0x42ab08)
    check(u.reg_read(UC_ARM_REG_R1), unit4)
    u.mem_write(SP+0xc, pack('<H', 6))
    segment(0x42ab14, 0x42ab20)
    alloc = free = 0
    for unit, weight in ((unit1, 1), (unit2, 2), (unit4, 4)):
        for op in (1, 2):
            call(0x42ab6c, op, unit, stop=0x42abc6)
            alloc += weight if op == 1 else 0
            free += weight if op == 2 else 0
            check(tuple(u.reg_read(r) for r in REGS[:3]), (alloc, free, 24))
    print('RAW ledger: max query 0x5056e, fixture 6 -> 24; weights 1/2/4, not frame counts')

    # Both MemQue indices, push-back then push-front. Supply only the node
    # allocator result; let stock code copy the keys and update both links.
    u.mem_write(0x1049730, image[0x1049730-BASE:0x1049778-BASE])
    put(0x1049738, 4)  # fixture: node pool not exhausted
    for index, head in enumerate((0x104974c, 0x1049760)):
        check(word(0x1049770+4*index), head-4)
        check(word(head-4), 0xd9c470)
        first = TABLE+0x200+index*0x20
        second = first+16
        for fn, node, key in ((0xa65606, first, 7), (0xa6564c, second, 8)):
            check(call(fn, index, 0, SEQ, key, stop=0xa658e6), 0x1049730)
            u.reg_write(UC_ARM_REG_R0, node)
            check(segment(0xa658ea, END), 1)
        check(unpack('<3I', u.mem_read(head, 12)), (second, first, 2))
        check(unpack('<4I', u.mem_read(first, 16)), (head, second, SEQ, 7))
        check(unpack('<4I', u.mem_read(second, 16)), (first, head, SEQ, 8))
        call(0xa65694, index, 0, SEQ, 7, stop=0xa656c4)  # tail, not head
        call(0xa65694, index, 0, SEQ+1, 8, stop=0xa656c4)
        check(call(0xa65694, index, 0, SEQ, 8, stop=0xa65742), 1)
    print('MemQue: both indices carry two links and two request keys per node')

    # Mode 1 NotifyDrawReview, after the optional trace. Distinguish
    # ContID from ExposureID, capture_id and the final count. No send.
    put(C+0x208, 73)
    put(C+0x5ac8, 904)
    u.reg_write(UC_ARM_REG_SP, SP-0x400)
    u.reg_write(UC_ARM_REG_R10, C)
    u.reg_write(UC_ARM_REG_R5, 4)
    segment(0x446b7e, 0x446be4)
    review = bytes(u.mem_read(SP-0x400+0x130, 20))
    check(unpack('<BxHIIII', review), (4, 0x1005, SEQ, 0xf000, 904, 39))
    put(C+0x208, 39)

    # Inject clock *results* only, never map or read a hardware register.
    # The per-object copy remains at 0x10. ExpEnd reloads the shared latch,
    # so a subsequent callback can change the computed interval in isolation.
    check(word(C+0xb6c), 0xfffffff0)
    put(C+0x12f0, 3)
    for tick, expected in ((0x10, 35), (0x20, 51)):
        call(0x44d2be, tick, stop=0x44d2d0)
        if tick == 0x10:
            call(0x459124, C, stop=0x45913a)
        u.reg_write(UC_ARM_REG_R4, C)
        segment(0x4410de, 0x4410f6)
        check((word(C+0xb48), word(C+0x665c)), (0x10, expected))
    print('ExpEnd: object tick unchanged, shared callback changes corrected interval 35 -> 51')

    # Model the proposed filter by calling the entry packer only five times.
    # Capture IDs are independent fixture inputs, NOT derived by the allocator.
    u.mem_write(0x155d54b, b'\x01')  # exercise optional pre-send counter
    prepared = 0
    for capture in range(900, 905):
        call(0xa6be50, SEQ, capture, PARAM, PARAM+16, stop=0xa6be8c)
        dest, src, length = (u.reg_read(reg) for reg in REGS[:3])
        check((dest, src, length), (SP-24, PARAM+16, 12))
        u.mem_write(dest, bytes(u.mem_read(src, length)))  # memcpy only
        msg = segment(0xa6be90, 0xa6bebc)
        check(unpack('<HHII', u.mem_read(msg, 12)), (4, 0x1017, SEQ, capture))
        check(u.reg_read(UC_ARM_REG_R1), 0x24)
        prepared += 1
    check(u.mem_read(0x155d549, 1)[0], prepared)

    # Skip cleanup, device control and tracing, preserving callee-saved
    # registers. No claim about side effects of the skipped calls. Count is
    # already latched in r9 before the first skipped call (0x4297f4).
    call(0x4297a4, 0, stop=0x4297f4)
    segment(0x4297f8, 0x429822)
    segment(0x429826, 0x429838)
    segment(0x42983c, 0x429876)
    msg = segment(0x42987a, 0x429896)
    check(unpack('<BxHIII', u.mem_read(msg, 16)), (4, 0x1007, SEQ, 0xf000, 40))
    print('5 x 1017 prepared, 1007 still reports 40; no notifications sent, no RAW captured')
    if ap is not None:
        check_group(ap, bytes(u.mem_read(msg, 16)), prepared, review)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cp', type=Path)
    parser.add_argument('--device', action='store_true', help='require the pinned SDB CP image instead of stock')
    parser.add_argument('--stock-ap', type=Path, help='also check normal AP group closure in appFw.so')
    args = parser.parse_args()
    replay(args.cp.read_bytes(), args.stock_ap.read_bytes() if args.stock_ap else None, device=args.device)
