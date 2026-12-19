#include "cpu_common.h"

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */

static uint64_t get_reg(const CPU *cpu, int id)
{
    if (id < 0 || id >= RNONE)
        return 0;
    return cpu->reg[id];
} /* 读取寄存器 */

static int valid_instruction(int icode, int ifun)
{
    switch (icode) {
    case I_HALT:
    case I_NOP:
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
    case I_POPQ:
        return ifun == 0;
    case I_RRMOVQ:
    case I_JMP:
        return ifun >= 0 && ifun <= 6;
    case I_ALU:
        return ifun >= 0 && ifun <= 3;
    default:
        return 0;
    }
} /* 指令集定义与检验 */

void fetch(CPU *cpu)
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return; /* 若非AOK的正常状态则停止运行 */
    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 15);
    cpu->rA = RNONE;
    cpu->rB = RNONE;
    cpu->cnd = 0; /* 防止cnd遗留导致PC被异常更新 */

    if (!valid_instruction(cpu->icode, cpu->ifun)) {
        cpu->stat = INS;
        return;
    } /* INS非法指令处理 */

    if (cpu->icode == I_HALT) {
        cpu->stat = HLT;
        return;
    } /* HLT停机处理 */

    /* ADR非法地址已在cpu_common中被处理 */

    int need_regids = 0;
    int need_valC = 0;
    switch (cpu->icode) {
    case I_RRMOVQ:
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
    case I_PUSHQ:
    case I_POPQ:
        need_regids = 1;
        break;
    default:
        break;
    }
    switch (cpu->icode) {
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_JMP:
    case I_CALL:
        need_valC = 1;
        break;
    default:
        break;
    } /* 确定需要补足的长度 */

    uint64_t next = cpu->pc + 1;
    if (need_regids) {
        uint64_t byte1 = read_mem(cpu, next, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(byte1 >> 4);
        cpu->rB = (int)(byte1 & 15);
        next += 1;
    }
    if (need_valC) {
        cpu->valC = read_mem(cpu, next, 8);
        if (cpu->stat != AOK) return;
        next += 8;
    }
    cpu->valP = next; /* 计算valP */
}

void decode(CPU *cpu)
{
    cpu->valA = 0;
    cpu->valB = 0;

    switch (cpu->icode) {
    case I_RRMOVQ: /* rrmovq/cmovXX只需读源寄存器rA */
        cpu->valA = get_reg(cpu, cpu->rA);
        break;
    case I_RMMOVQ: /* rmmovq读数据和基址rA, D(rB) */
        cpu->valA = get_reg(cpu, cpu->rA);
        cpu->valB = get_reg(cpu, cpu->rB);
        break;
    case I_MRMOVQ: /* mrmovq只需读基址D(rB) */
        cpu->valB = get_reg(cpu, cpu->rB);
        break;
    case I_ALU:    /* OPq读两个操作数 */
        cpu->valA = get_reg(cpu, cpu->rA);
        cpu->valB = get_reg(cpu, cpu->rB);
        break;
    case I_CALL:   /* 读取栈指针供子程序使用 */
        cpu->valB = get_reg(cpu, RSP);
        break;
    case I_RET:    /* 读取栈指针既作地址也供加法使用 */
        cpu->valA = get_reg(cpu, RSP);
        cpu->valB = get_reg(cpu, RSP);
        break;
    case I_PUSHQ:  /* 压入 rA，栈指针为基址 */
        cpu->valA = get_reg(cpu, cpu->rA);
        cpu->valB = get_reg(cpu, RSP);
        break;
    case I_POPQ:   /* 以旧栈指针为读取地址，并计算新栈指针 */
        cpu->valA = get_reg(cpu, RSP);
        cpu->valB = get_reg(cpu, RSP);
        break;
    default:
        break;
    }
}

void execute(CPU *cpu)
{
    cpu->valE = 0;
    cpu->cnd = 0;

    switch (cpu->icode) {
    case I_ALU: {
        uint64_t a = cpu->valA;
        uint64_t b = cpu->valB;
        uint64_t result;
        int overflow = 0;
        switch (cpu->ifun) {
        case 0: /* addq */
            result = b + a;
            overflow = (int)(((a ^ result) & (b ^ result)) >> 63);
            break;
        case 1: /* subq */
            result = b - a;
            overflow = (int)(((a ^ b) & (b ^ result)) >> 63);
            break;
        case 2: /* andq */
            result = b & a;
            break;
        default: /* xorq */
            result = b ^ a;
            break;
        }
        cpu->valE = result;
        cpu->zf = (result == 0);
        cpu->sf = (int)((result >> 63) & 1);
        cpu->of = overflow;
        break;
    }
    case I_RRMOVQ:
        cpu->valE = cpu->valA; /* 存入寄存器 */
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_IRMOVQ:
        cpu->valE = cpu->valC; /* 立即数存入寄存器 */
        break;
    case I_RMMOVQ:
    case I_MRMOVQ:
        cpu->valE = cpu->valB + cpu->valC; /* 计算存入寄存器的地址 */
        break;
    case I_JMP:
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_CALL:
        cpu->valE = cpu->valB - 8;
        break;
    case I_RET:
        cpu->valE = cpu->valB + 8;
        break;
    case I_PUSHQ:
        cpu->valE = cpu->valB - 8;
        break;
    case I_POPQ:
        cpu->valE = cpu->valB + 8;
        break;
    default:
        break;
    }
}

void memory_stage(CPU *cpu)
{
    cpu->valM = 0;

    switch (cpu->icode) {
    case I_RMMOVQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_PUSHQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    case I_POPQ:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    case I_RET:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    default:
        break;
    }
}

void write_back(CPU *cpu)
{
    int dstE = RNONE;
    int dstM = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ: /* 条件不成立时不写回 */
        if (cpu->cnd)
            dstE = cpu->rB;
        break;
    case I_IRMOVQ:
    case I_ALU:
        dstE = cpu->rB;
        break;
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
        dstE = RSP;
        break;
    case I_POPQ:
        dstE = RSP;
        dstM = cpu->rA;
        break;
    case I_MRMOVQ:
        dstM = cpu->rA;
        break;
    default:
        break;
    }

    if (dstE != RNONE)
        cpu->reg[dstE] = cpu->valE;
    /* 后写 valM，因此 popq %rsp 时内存读出的值覆盖 rsp+8。 */
    if (dstM != RNONE)
        cpu->reg[dstM] = cpu->valM;
}

void update_pc(CPU *cpu)
{
    switch (cpu->icode) {
    case I_JMP:
        cpu->pc = cpu->cnd ? cpu->valC : cpu->valP;
        break;
    case I_CALL:
        cpu->pc = cpu->valC;
        break;
    case I_RET:
        cpu->pc = cpu->valM;
        break;
    default:
        cpu->pc = cpu->valP;
        break;
    }
}
